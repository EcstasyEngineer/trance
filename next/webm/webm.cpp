#include "webm/webm.h"

#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>
#include <vpx/vpx_frame_buffer.h>

#include <tmmintrin.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

namespace webm {

using core::Colours, core::Layout, media::Buffer, std::size_t, std::uint32_t, std::uint64_t, std::uint8_t;

namespace {

// A nonsense time would freeze one frame on screen or spin the decoder.
bool sane(float delay) { return delay >= 1.0f / 240.0f && delay <= 10.0f; }

// The bits of a frame's header, from the top down.
struct Header {
    Bytes d;
    size_t at = 0;
    uint32_t take(int n) {
        uint32_t v = 0;
        for (; n > 0; --n, ++at) v = v << 1 | (at / 8 < d.size() ? d[at / 8] >> (7 - at % 8) & 1 : 0);
        return v;
    }
    uint64_t size() {
        const uint64_t w = uint64_t{take(16)} + 1;
        return w * (uint64_t{take(16)} + 1);
    }
};

uint64_t largest_vp9(Bytes frame) {
    Header h{frame};
    if (h.take(2) != 2) return 0;
    const uint32_t low = h.take(1), profile = low | h.take(1) << 1;
    if (profile == 3) h.take(1);
    // "Show an old frame".
    if (h.take(1)) return 0;
    const bool inter = h.take(1) == 1, shown = h.take(1) == 1, resilient = h.take(1) == 1;
    const auto skip_colours = [&] {
        if (profile >= 2) h.take(1);
        if (h.take(3) != 7) {
            h.take(1);
            if (profile & 1) h.take(3);
        } else if (profile & 1) {
            h.take(1);
        }
    };
    if (!inter) {
        h.take(24);
        skip_colours();
        return h.size();
    }
    const bool intra = !shown && h.take(1) == 1;
    if (!resilient) h.take(2);
    if (intra) {
        h.take(24);
        if (profile > 0) skip_colours();
        h.take(8);
        return h.size();
    }
    // Which frames it refreshes, and refers to; then whether it has the size of one of those.
    h.take(8 + 3 * 4);
    for (int i = 0; i < 3; ++i) if (h.take(1)) return 0;
    return h.size();
}

// `to` pixels of `from`, each the mean of four. Where a row or column is missing at the end, the last one serves again.
void halve(const uint8_t* from, size_t stride, size_t w, size_t h, uint8_t* to, size_t out_stride, size_t out_w, size_t out_h) {
    const __m128i ones = _mm_set1_epi8(1), two = _mm_set1_epi16(2);
    const auto load = [](const uint8_t* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
    for (size_t y = 0; y < out_h; ++y) {
        const uint8_t* const a = from + std::min(y * 2, h - 1) * stride;
        const uint8_t* const b = from + std::min(y * 2 + 1, h - 1) * stride;
        uint8_t* const out = to + y * out_stride;
        size_t x = 0;
        for (; x + 16 <= out_w && x * 2 + 32 <= w; x += 16) {
            const auto four = [&](size_t at) {
                const __m128i sum = _mm_add_epi16(_mm_maddubs_epi16(load(a + at), ones), _mm_maddubs_epi16(load(b + at), ones));
                return _mm_srli_epi16(_mm_add_epi16(sum, two), 2);
            };
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + x), _mm_packus_epi16(four(x * 2), four(x * 2 + 16)));
        }
        for (; x < out_w; ++x) {
            const size_t l = std::min(x * 2, w - 1), r = std::min(x * 2 + 1, w - 1);
            out[x] = static_cast<uint8_t>((a[l] + a[r] + b[l] + b[r] + 2) >> 2);
        }
    }
}

// Frames for VP9, counted, so that no file can take more than it is allowed. They are kept from frame to frame, and one of another size
// is given back.
class Frames {
public:
    explicit Frames(size_t most) : most_(most) {}
    ~Frames() { for (Slot& s : slots_) std::free(s.at); }
    Frames(const Frames&) = delete;

    static int get(void* self, size_t size, vpx_codec_frame_buffer_t* out) { return static_cast<Frames*>(self)->take(size, out); }
    static int release(void*, vpx_codec_frame_buffer_t* frame) {
        if (frame->priv) static_cast<Slot*>(frame->priv)->used = false;
        frame->priv = nullptr;
        return 0;
    }

private:
    struct Slot {
        void* at = nullptr;
        size_t size = 0;
        bool used = false;
    };
    int take(size_t size, vpx_codec_frame_buffer_t* out) {
        Slot* found = nullptr;
        for (Slot& s : slots_) if (!s.used && s.size == size) found = &s;
        if (!found) {
            for (Slot& s : slots_) {
                if (s.used) continue;
                std::free(std::exchange(s.at, nullptr));
                held_ -= std::exchange(s.size, 0);
                found = &s;
            }
            if (!found || size > most_ - held_) return -1;
            // libvpx wants it zeroed the first time.
            found->at = std::calloc(size, 1);
            if (!found->at) return -1;
            found->size = size;
            held_ += size;
        }
        found->used = true;
        *out = {static_cast<uint8_t*>(found->at), found->size, found};
        return 0;
    }

    size_t most_, held_ = 0;
    // As many as libvpx can hold at once.
    Slot slots_[VP9_MAXIMUM_REF_BUFFERS + VPX_MAXIMUM_WORK_BUFFERS];
};

class Decoder {
public:
    Decoder(Codec codec, size_t memory) : codec_(codec), memory_(memory), frames_(memory) {}
    ~Decoder() { close(); }
    Decoder(const Decoder&) = delete;

    // The picture in `packet`, or null if it has none to show; `why` says whether that is so because something is wrong.
    const vpx_image_t* decode(Bytes packet, Fault& why) {
        why = Fault::None;
        // libvpx takes the memory for what a frame says of itself before it has looked at anything else: four pictures for VP8, and for
        // VP9, whose own are counted, some 150 bytes for every 64 pixels and as much again for motion.
        const uint64_t pixels = largest(codec_, packet);
        if (pixels * (codec_ == Codec::Vp8 ? 13 : 9) / 2 > memory_) return why = Fault::TooBig, nullptr;
        why = Fault::Frame;
        if (!open_ && !start()) return nullptr;
        const vpx_codec_err_t e = vpx_codec_decode(&at_, packet.data(), static_cast<unsigned>(packet.size()), nullptr, 0);
        if (e != VPX_CODEC_OK) {
            if (e == VPX_CODEC_MEM_ERROR) why = Fault::TooBig;
            if (e == VPX_CODEC_UNSUP_BITSTREAM && codec_ == Codec::Vp9) why = Fault::Profile;
            // What it has decoded of a damaged frame is not shown.
            vpx_codec_iter_t rest = nullptr;
            while (vpx_codec_get_frame(&at_, &rest)) {}
            return nullptr;
        }
        const vpx_image_t* last = nullptr;
        vpx_codec_iter_t iter = nullptr;
        while (const vpx_image_t* p = vpx_codec_get_frame(&at_, &iter)) last = p;
        if (last && last->fmt != VPX_IMG_FMT_I420) return why = Fault::Profile, nullptr;
        why = Fault::None;
        return last;
    }

private:
    bool start() {
        // One thread: another film beside this one makes better use of the next processor.
        const vpx_codec_dec_cfg_t one{1, 0, 0};
        open_ = vpx_codec_dec_init(&at_, codec_ == Codec::Vp8 ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx(), &one, 0) == VPX_CODEC_OK;
        if (open_ && codec_ == Codec::Vp9) vpx_codec_set_frame_buffer_functions(&at_, Frames::get, Frames::release, &frames_);
        return open_;
    }
    void close() {
        if (open_) vpx_codec_destroy(&at_);
        open_ = false;
    }

    Codec codec_;
    size_t memory_;
    bool open_ = false;
    Frames frames_;
    vpx_codec_ctx_t at_ = {};
};

class Player final : public Film {
public:
    Player(Movie movie, uint32_t max_side, size_t memory)
        : movie_(std::move(movie)), codec_(movie_.codec, movie_.alpha ? memory / 2 : memory), alpha_(movie_.codec, memory / 2) {
        limit(max_side);
        const float declared = movie_.default_duration_ns > 0 ? static_cast<float>(movie_.default_duration_ns) / 1e9f
                             : movie_.frame_rate > 0         ? static_cast<float>(1.0 / movie_.frame_rate)
                                                             : 0.0f;
        delay_ = sane(declared) ? declared : DEFAULT_DELAY;
    }

    bool next(Buffer& sheet, Frame& frame, const Fetch& fetch, Fault& why) override {
        for (;;) {
            const auto p = movie_.next(chunk_, cursor_, fetch, why);
            if (!p) {
                blame(why);
                break;
            }
            if (!paint(*p, sheet, frame, why)) {
                blame(why);
                continue;
            }
            if (const auto then = movie_.due(chunk_, cursor_, vp9() ? [](Bytes) { return true; } : [](Bytes b) { return (b[0] & 16) != 0; })) {
                const float gap = static_cast<float>(*then - p->time_ns) / 1e9f;
                if (p->time_ns >= 0 && sane(gap)) delay_ = gap;
            }
            frame.delay = delay_;
            any_ = true;
            why = Fault::None;
            return true;
        }
        why = any_ ? Fault::None : fault_ != Fault::None ? fault_ : Fault::Empty;
        return false;
    }

    void reset() override {
        cursor_ = {};
        any_ = false;
        fault_ = Fault::None;
    }
    void limit(uint32_t max_side) override { max_side_ = std::max(max_side, 1u); }
    uint32_t width() const override { return static_cast<uint32_t>(std::min<uint64_t>(movie_.width, 65536)); }
    uint32_t height() const override { return static_cast<uint32_t>(std::min<uint64_t>(movie_.height, 65536)); }
    float at_least() const override { return static_cast<float>(movie_.least_ns()) / 1e9f; }
    Fault fault() const override { return fault_; }

private:
    bool vp9() const { return movie_.codec == Codec::Vp9; }
    void blame(Fault why) { if (fault_ == Fault::None) fault_ = why; }

    // How often to halve.
    int halvings(size_t w, size_t h) const {
        size_t side = std::max(w, h);
        int n = 0;
        while (n < 3 && side * 2 >= size_t{max_side_} * 3 && std::min(w, h) >> (n + 1) > 0) side /= 2, ++n;
        return n;
    }

    // Plane `i` of `p`, halved `n` times, into `w` by `h` places.
    void put(const vpx_image_t* p, int i, size_t from_w, size_t from_h, int n, uint8_t* to, size_t stride, size_t w, size_t h) {
        const uint8_t* from = p->planes[i];
        auto from_stride = static_cast<size_t>(p->stride[i]);
        for (; n > 1; --n) {
            const size_t half_w = (from_w + 1) / 2, half_h = (from_h + 1) / 2;
            // The second time it shrinks in place, which is safe because it only ever reads ahead of what it writes.
            if (from != spare_.data() && spare_.size() < half_w * half_h) spare_.hold(half_w * half_h);
            halve(from, from_stride, from_w, from_h, spare_.data(), half_w, half_w, half_h);
            from = spare_.data();
            from_stride = from_w = half_w;
            from_h = half_h;
        }
        if (n == 1) return halve(from, from_stride, from_w, from_h, to, stride, w, h);
        for (size_t y = 0; y < h; ++y) std::memcpy(to + y * stride, from + y * from_stride, w);
    }

    // False if this packet only serves later ones, or, as `why` says, is damaged.
    bool paint(const Packet& p, Buffer& sheet, Frame& frame, Fault& why) {
        const Bytes chunk = chunk_, packet = chunk.subspan(p.at, p.len);
        if (vp9()) if (const auto said = spoken(packet)) said_ = *said;
        const vpx_image_t* const image = codec_.decode(packet, why);
        const vpx_image_t* solid = nullptr;
        if (movie_.alpha && p.alpha_len > 0) {
            // Its decoder needs the hidden packets too. One that cannot be read leaves the picture solid.
            Fault ignored;
            solid = alpha_.decode(chunk.subspan(p.alpha_at, p.alpha_len), ignored);
        }
        if (!image) return false;
        const size_t from_w = image->d_w, from_h = image->d_h;
        if (solid && (solid->d_w != from_w || solid->d_h != from_h)) solid = nullptr;
        const int n = halvings(from_w, from_h);
        const size_t w = from_w >> n, h = from_h >> n;
        frame.picture = {0, static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
        frame.layout = solid ? Layout::PlanesAlpha : Layout::Planes;
        frame.colours = colours_for(vp9(), movie_.colour, said_, image->d_w, image->d_h);
        try {
            sheet.hold(core::picture_bytes(frame.picture, frame.layout));
            const size_t stride = core::texels_across(frame.picture, frame.layout), half = stride / 2, half_h = (h + 1) / 2;
            put(image, VPX_PLANE_Y, from_w, from_h, n, sheet.data(), stride, w, h);
            uint8_t* const chroma = sheet.data() + stride * h;
            put(image, VPX_PLANE_U, (from_w + 1) / 2, (from_h + 1) / 2, n, chroma, stride, half, half_h);
            put(image, VPX_PLANE_V, (from_w + 1) / 2, (from_h + 1) / 2, n, chroma + half, stride, half, half_h);
            if (solid) put(solid, VPX_PLANE_Y, from_w, from_h, n, chroma + stride * half_h, stride, w, h);
            // Nobody samples the place beside an odd width, but it is sent.
            for (size_t y = 0; w < stride && y < h; ++y) {
                sheet.data()[y * stride + w] = sheet[y * stride + w - 1];
                if (solid) chroma[(half_h + y) * stride + w] = chroma[(half_h + y) * stride + w - 1];
            }
        } catch (const std::bad_alloc&) {
            why = Fault::TooBig;
            return false;
        }
        return true;
    }

    Movie movie_;
    Movie::Cursor cursor_;
    // The part of the file being played.
    std::vector<uint8_t> chunk_;
    Decoder codec_, alpha_;
    uint32_t max_side_ = 1;
    Buffer spare_;
    // By the latest VP9 key frame that spoke of colours.
    Said said_;
    // The last frame's, for one that does not say how long it lasts.
    float delay_ = DEFAULT_DELAY;
    bool any_ = false;
    Fault fault_ = Fault::None;
};

}  // namespace

uint64_t largest(Codec codec, Bytes packet) {
    if (codec == Codec::Vp8) {
        if (packet.size() < 10 || packet[0] & 1) return 0;
        return uint64_t{(packet[6] | packet[7] << 8) & 0x3fffu} * ((packet[8] | packet[9] << 8) & 0x3fffu);
    }
    if (packet.empty()) return 0;
    // Several frames may share a packet, and then the end of it says how long each is.
    const uint8_t mark = packet.back();
    const size_t each = (mark >> 3 & 3) + 1u, count = (mark & 7) + 1u, index = 2 + each * count;
    if ((mark & 0xe0) != 0xc0 || packet.size() < index || packet[packet.size() - index] != mark) return largest_vp9(packet);
    uint64_t most = 0;
    size_t at = 0;
    for (size_t i = 0; i < count && at < packet.size(); ++i) {
        size_t size = 0;
        for (size_t k = 0; k < each; ++k) size |= size_t{packet[packet.size() - index + 1 + i * each + k]} << (8 * k);
        most = std::max(most, largest_vp9(packet.subspan(at)));
        at += size;
    }
    return most;
}

core::Colours colours(double kr, double kb, bool full) {
    const double kg = 1 - kr - kb, c = full ? 1 : 255.0 / 224.0;
    const double rv = c * 2 * (1 - kr), bu = c * 2 * (1 - kb);
    return {full ? 0.0f : 16.0f / 255.0f, full ? 1.0f : 255.0f / 219.0f, static_cast<float>(rv), static_cast<float>(-bu * kb / kg),
            static_cast<float>(-rv * kr / kg), static_cast<float>(bu)};
}

std::optional<Said> spoken(Bytes p) {
    // Marker, profile 0, "show an old frame", "not a key frame", two flags, 24 fixed bits, three of colour space and one of range.
    if (p.size() < 5 || (p[0] & 0xFC) != 0x80 || p[1] != 0x49 || p[2] != 0x83 || p[3] != 0x42) return std::nullopt;
    constexpr uint8_t MATRIX[8] = {0, 6, 1, 6, 7, 9, 0, 0};
    const Said said{MATRIX[p[4] >> 5], (p[4] & 16) != 0};
    if (said == Said{}) return std::nullopt;
    return said;
}

core::Colours colours_for(bool vp9, Said file, Said video, uint32_t width, uint32_t height) {
    const uint64_t kind = video.matrix != 0 ? video.matrix : file.matrix;
    const bool full = video.full || file.full;
    switch (kind) {
        case 1: return colours(0.2126, 0.0722, full);
        case 4: case 5: case 6: return colours(0.299, 0.114, full);
        case 7: return colours(0.212, 0.087, full);
        case 9: case 10: return colours(0.2627, 0.0593, full);
        default: return vp9 && (width >= 1280 || height > 576) ? colours(0.2126, 0.0722, full) : colours(0.299, 0.114, full);
    }
}

std::unique_ptr<Film> Film::open(uint64_t size, uint32_t max_side, size_t memory, const Fetch& fetch, Fault& why) {
    auto movie = Movie::open(size, fetch, why);
    if (!movie) return nullptr;
    return std::make_unique<Player>(std::move(*movie), max_side, memory);
}

}  // namespace webm
