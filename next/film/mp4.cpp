#include "film/mp4.h"

#include <windows.h>

#include <codecapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <vector>

#include "film/wide.h"

namespace film {

namespace {

using Microsoft::WRL::ComPtr;

// Windows counts time in units of 100 ns.
constexpr std::uint64_t SECOND = 10'000'000;
// Samples handed over at a time, both ears together.
constexpr std::size_t BLOCK = 8192;
// Pictures under way at once. Fewer leave the encoder idle, more only take memory.
constexpr std::size_t POOL = 4;
// An encoder that keeps more than that to itself gets another after every two seconds of waiting, up to `MOST`. One that has not moved
// for `STUCK` has failed without saying so.
constexpr std::uint64_t PATIENCE = 2'000'000'000;
constexpr std::size_t MOST = 12;
constexpr std::uint64_t STUCK = 20'000'000'000;
constexpr std::uint32_t LARGEST = 16384;
// Bytes a second of sound: 192 kbit/s, the most the encoder has.
constexpr std::uint32_t AAC_BYTES = 24000;

// Windows' own error number where the result merely wraps one.
std::uint32_t plain(HRESULT hr) {
    const auto x = static_cast<std::uint32_t>(hr);
    return x >> 16 == 0x8007 ? x & 0xFFFF : x;
}

// Whether it went well; if not, `bad` says so.
bool good(HRESULT hr, Bad& bad) {
    if (SUCCEEDED(hr)) return true;
    const std::uint32_t code = plain(hr);
    bad = code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL ? Bad{Bad::Kind::DiskFull} : Bad{Bad::Kind::Failed, code};
    return false;
}

bool cannot_write(std::uint32_t code, Bad& bad) {
    bad = {Bad::Kind::CannotWrite, code};
    return false;
}

// Refuses before any work is done what could not be put in place at the end: a folder, a file that is read-only, or one that is open
// elsewhere.
bool may_replace(const std::wstring& path, bool wanted, Bad& bad) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        return wanted || cannot_write(ERROR_FILE_EXISTS, bad);
    }
    const DWORD code = GetLastError();
    return code == ERROR_FILE_NOT_FOUND || cannot_write(code, bad);
}

// Whether the file has its table of contents, the `moov` part, which is written last. Without one no player can show it.
bool is_whole(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::uint64_t at = 0;
    unsigned char head[16];
    const auto piece = [&](std::uint64_t from, DWORD most) {
        LARGE_INTEGER to;
        to.QuadPart = static_cast<LONGLONG>(from);
        DWORD done = 0;
        return SetFilePointerEx(file, to, nullptr, FILE_BEGIN) && ReadFile(file, head, most, &done, nullptr) ? done : 0;
    };
    const auto number = [&](int from, int count) {
        std::uint64_t n = 0;
        for (int i = from; i < from + count; ++i) n = n << 8 | head[i];
        return n;
    };
    bool found = false;
    // Each part begins with its length and its name. A film has only a few.
    for (int i = 0; i < 64; ++i) {
        const DWORD got = piece(at, 16);
        if (got < 8) break;
        std::uint64_t size = number(0, 4);
        if (size == 1 && got == 16) size = number(8, 8);
        if (size < 8 || size > 1ull << 60) break;
        at += size;
        if (std::memcmp(head + 4, "moov", 4) == 0) {
            found = piece(at - 1, 1) == 1;
            break;
        }
    }
    CloseHandle(file);
    return found;
}

// Gives a whole film that is still called `.part` another name, so that the next one does not take its place.
bool set_aside(const std::string& path, const std::wstring& part, Bad& bad) {
    if (!is_whole(part)) return true;
    for (int n = 1; n < 1000; ++n) {
        if (MoveFileExW(part.c_str(), wide_path(path + "." + std::to_string(n) + ".part").c_str(), 0)) return true;
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS) return cannot_write(code, bad);
    }
    return cannot_write(ERROR_FILE_EXISTS, bad);
}

// Writes a little to see whether the disk takes it. Media Foundation would wait for ever on a disk that is already full.
bool may_write(const std::wstring& part, Bad& bad) {
    const HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return cannot_write(GetLastError(), bad);
    const std::vector<char> some(65536);
    DWORD done = 0;
    const bool written = WriteFile(file, some.data(), static_cast<DWORD>(some.size()), &done, nullptr) != 0;
    const DWORD code = GetLastError();
    CloseHandle(file);
    if (written) return true;
    DeleteFileW(part.c_str());
    if (code != ERROR_DISK_FULL) return cannot_write(code, bad);
    bad = {Bad::Kind::DiskFull};
    return false;
}

struct Setting {
    const GUID& key;
    UINT32 value;
};

HRESULT set(IMFAttributes* a, std::initializer_list<Setting> all) {
    for (const Setting& s : all) {
        if (const HRESULT hr = a->SetUINT32(s.key, s.value); FAILED(hr)) return hr;
    }
    return S_OK;
}

HRESULT media_type(const GUID& major, const GUID& sub, std::initializer_list<Setting> all, ComPtr<IMFMediaType>& out) {
    HRESULT hr = MFCreateMediaType(&out);
    if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_MAJOR_TYPE, major);
    if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_SUBTYPE, sub);
    return SUCCEEDED(hr) ? set(out.Get(), all) : hr;
}

HRESULT video_type(const GUID& sub, const Options& o, ComPtr<IMFMediaType>& out) {
    // Whole pictures, not fields; BT.709 throughout; 16 to 235; chroma level with the left pixel.
    HRESULT hr = media_type(MFMediaType_Video, sub,
                            {{MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive},
                             {MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709},
                             {MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709},
                             {MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709},
                             {MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235},
                             {MF_MT_VIDEO_CHROMA_SITING, MFVideoChromaSubsampling_MPEG2}},
                            out);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, o.width, o.height);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, o.rate.pictures, o.rate.seconds);
    return SUCCEEDED(hr) ? MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1) : hr;
}

HRESULT audio_type(const GUID& sub, std::uint32_t bytes_a_second, ComPtr<IMFMediaType>& out) {
    return media_type(MFMediaType_Audio, sub,
                      {{MF_MT_AUDIO_SAMPLES_PER_SECOND, SAMPLE_RATE},
                       {MF_MT_AUDIO_NUM_CHANNELS, 2},
                       {MF_MT_AUDIO_BITS_PER_SAMPLE, 16},
                       {MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytes_a_second}},
                      out);
}

struct Streams {
    ComPtr<IMFSinkWriter> writer;
    DWORD video = 0, audio = 0;
};

HRESULT add_streams(const Options& o, Streams& s) {
    ComPtr<IMFMediaType> out, in;
    ComPtr<IMFAttributes> how;
    HRESULT hr = video_type(MFVideoFormat_H264, o, out);
    // The encoders insist on a bitrate, and ignore it when asked for quality.
    if (SUCCEEDED(hr)) hr = set(out.Get(), {{MF_MT_AVG_BITRATE, 20'000'000}, {MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High}});
    if (SUCCEEDED(hr)) hr = video_type(MFVideoFormat_NV12, o, in);
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&how, 3);
    // Pictures stored out of order would start the film late: the file says nothing that lets a player make up for it.
    if (SUCCEEDED(hr)) hr = set(how.Get(), {{CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality}, {CODECAPI_AVEncCommonQuality, o.quality}, {CODECAPI_AVEncMPVDefaultBPictureCount, 0}});
    if (SUCCEEDED(hr)) hr = s.writer->AddStream(out.Get(), &s.video);
    if (SUCCEEDED(hr)) hr = s.writer->SetInputMediaType(s.video, in.Get(), how.Get());
    out.Reset();
    in.Reset();
    if (SUCCEEDED(hr)) hr = audio_type(MFAudioFormat_AAC, AAC_BYTES, out);
    if (SUCCEEDED(hr)) hr = audio_type(MFAudioFormat_PCM, SAMPLE_RATE * 4, in);
    if (SUCCEEDED(hr)) hr = in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    if (SUCCEEDED(hr)) hr = s.writer->AddStream(out.Get(), &s.audio);
    if (SUCCEEDED(hr)) hr = s.writer->SetInputMediaType(s.audio, in.Get(), nullptr);
    return SUCCEEDED(hr) ? s.writer->BeginWriting() : hr;
}

std::optional<Streams> start(const std::wstring& part, const Options& o, bool hardware, Bad& bad) {
    ComPtr<IMFByteStream> file;
    if (const HRESULT hr = MFCreateFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, part.c_str(), &file); FAILED(hr)) {
        cannot_write(plain(hr), bad);
        return std::nullopt;
    }
    ComPtr<IMFAttributes> a;
    Streams s;
    HRESULT hr = MFCreateAttributes(&a, 3);
    if (SUCCEEDED(hr) && hardware) hr = a->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, 1);
    // `room` does the holding back: unlike the writer's own, it notices when nothing moves any more.
    if (SUCCEEDED(hr)) hr = a->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, 1);
    if (SUCCEEDED(hr)) hr = a->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    if (SUCCEEDED(hr)) hr = MFCreateSinkWriterFromURL(nullptr, file.Get(), a.Get(), &s.writer);
    if (!good(hr, bad)) return std::nullopt;
    if (good(add_streams(o, s), bad)) return s;
    if (bad.kind == Bad::Kind::Failed) bad.kind = Bad::Kind::NoEncoder;
    return std::nullopt;
}

// Hands a filled buffer to the writer as one sample lasting from `from` to `to`.
HRESULT send(IMFSinkWriter* writer, DWORD stream, IMFMediaBuffer* b, std::size_t bytes, std::uint64_t from, std::uint64_t to) {
    ComPtr<IMFSample> sample;
    HRESULT hr = b->SetCurrentLength(static_cast<DWORD>(bytes));
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(b);
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(static_cast<LONGLONG>(from));
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(static_cast<LONGLONG>(to - from));
    return SUCCEEDED(hr) ? writer->WriteSample(stream, sample.Get()) : hr;
}

// Whether the encoder has let go of `b`: every holder counts one, and ours is the only one left.
bool idle(IMFMediaBuffer* b) {
    b->AddRef();
    return b->Release() == 1;
}

// COM and Media Foundation, loaded for as long as this is there, whichever thread asks.
struct Media {
    CO_MTA_USAGE_COOKIE cookie = nullptr;
    HRESULT com = CoIncrementMTAUsage(&cookie);
    HRESULT ready = SUCCEEDED(com) ? MFStartup(MF_VERSION, MFSTARTUP_LITE) : com;
    ~Media() {
        if (SUCCEEDED(ready)) MFShutdown();
        if (SUCCEEDED(com)) CoDecrementMTAUsage(cookie);
    }
};

}  // namespace

std::string Bad::text() const {
    const std::string number = " (Windows error " + std::to_string(code) + ")";
    switch (kind) {
    case Kind::Input: return "the film's size, rate or data makes no sense";
    case Kind::SoundBehind: return "the film's sound is over a second behind its pictures";
    case Kind::CannotWrite: return "the film cannot be written there" + number;
    case Kind::DiskFull: return "the disk is full";
    case Kind::NoEncoder: return "this computer has no encoder for such a film" + number;
    case Kind::Failed: return "encoding failed" + number;
    default: return {};
    }
}

std::uint64_t picture_time(core::FilmRate r, std::uint64_t n) {
    const std::uint64_t scaled = n * r.seconds;
    const std::uint64_t fps = r.pictures;
    return scaled / fps * SECOND + (scaled % fps * SECOND + fps / 2) / fps;
}

struct Movie::Parts {
    Options o;
    std::wstring path, part;
    // First to come and last to go.
    Media media;
    Streams to;
    HANDLE timer = nullptr;
    // Memory for pictures on their way through the encoder, used in turn.
    std::vector<ComPtr<IMFMediaBuffer>> pool;
    std::size_t next = 0;
    std::uint64_t pictures = 0;
    // Samples for each ear already handed over.
    std::uint64_t heard = 0;
    // Sound waiting to fill a block.
    std::vector<std::int16_t> block;
    bool finished = false;

    std::size_t picture_bytes() const { return std::size_t{o.width} * o.height * 3 / 2; }

    // Memory for the next picture, waiting for the encoder while it still has them all. Null, and why.
    IMFMediaBuffer* room(Bad& bad) {
        std::uint64_t since = 0;
        while (pool.empty() || !idle(pool[next].Get())) {
            const std::uint64_t now = core::now_ns();
            if (since == 0) since = now;
            if (pool.size() < POOL || (now - since > PATIENCE && pool.size() < MOST)) {
                ComPtr<IMFMediaBuffer> b;
                if (!good(MFCreateMemoryBuffer(static_cast<DWORD>(picture_bytes()), &b), bad)) return nullptr;
                pool.push_back(std::move(b));
                next = pool.size() - 1;
                break;
            }
            if (now - since > STUCK) {
                bad = {Bad::Kind::Failed, ERROR_TIMEOUT};
                return nullptr;
            }
            LARGE_INTEGER due;
            due.QuadPart = -5000;
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 20);
        }
        IMFMediaBuffer* const b = pool[next].Get();
        next = (next + 1) % pool.size();
        return b;
    }

    bool send_sound(Bad& bad) {
        const std::size_t n = block.size() / 2;
        if (n == 0) return true;
        const std::size_t bytes = n * 4;
        ComPtr<IMFMediaBuffer> b;
        BYTE* to_ = nullptr;
        if (!good(MFCreateMemoryBuffer(static_cast<DWORD>(bytes), &b), bad) || !good(b->Lock(&to_, nullptr, nullptr), bad)) return false;
        std::memcpy(to_, block.data(), bytes);
        b->Unlock();
        block.clear();
        if (!good(send(to.writer.Get(), to.audio, b.Get(), bytes, heard * SECOND / SAMPLE_RATE, (heard + n) * SECOND / SAMPLE_RATE), bad)) return false;
        heard += n;
        return true;
    }

    // Lets go of the file.
    void close() {
        to.writer.Reset();
        pool.clear();
        if (timer) CloseHandle(timer);
        timer = nullptr;
    }
};

Movie::Movie(std::unique_ptr<Parts> parts) : p_(std::move(parts)) {}

Movie::~Movie() {
    if (p_->finished) return;
    p_->close();
    DeleteFileW(p_->part.c_str());
}

std::unique_ptr<Movie> Movie::open(const std::string& path, const Options& o, Bad& bad) {
    if (o.width == 0 || o.height == 0 || o.width > LARGEST || o.height > LARGEST || o.width % 2 || o.height % 2 || o.rate.pictures == 0 || o.rate.seconds == 0 ||
        o.quality == 0 || o.quality > 100) {
        bad = {Bad::Kind::Input};
        return nullptr;
    }
    const std::wstring whole = wide_path(path), part = wide_path(path + ".part");
    if (!may_replace(whole, o.replace, bad) || !set_aside(path, part, bad) || !may_write(part, bad)) return nullptr;
    auto p = std::make_unique<Parts>();
    p->o = o;
    p->path = whole;
    p->part = part;
    p->block.reserve(BLOCK);
    // From here on whatever fails takes the file with it.
    std::unique_ptr<Movie> m(new Movie(std::move(p)));
    Parts& q = *m->p_;
    if (!good(q.media.ready, bad)) return nullptr;
    std::optional<Streams> s;
    if (o.hardware) s = start(part, o, true, bad);
    // A driver may offer an encoder and then refuse the size or rate.
    if (!s) s = start(part, o, false, bad);
    if (!s) return nullptr;
    bad = {};
    q.to = std::move(*s);
    q.timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!q.timer) q.timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    return m;
}

bool Movie::picture(std::span<const std::uint8_t> nv12, std::size_t stride, Bad& bad) {
    Parts& p = *p_;
    const std::size_t rows = std::size_t{p.o.height} * 3 / 2;
    if (stride < p.o.width || nv12.size() < stride * (rows - 1) + p.o.width) {
        bad = {Bad::Kind::Input};
        return false;
    }
    const std::uint64_t from = picture_time(p.o.rate, p.pictures);
    // Further behind, Media Foundation stops taking pictures and waits for sound that would never come.
    if ((p.heard + p.block.size() / 2) * SECOND / SAMPLE_RATE + SECOND < from) {
        bad = {Bad::Kind::SoundBehind};
        return false;
    }
    IMFMediaBuffer* const b = p.room(bad);
    BYTE* to = nullptr;
    if (!b || !good(b->Lock(&to, nullptr, nullptr), bad)) return false;
    if (stride == p.o.width) {
        std::memcpy(to, nv12.data(), p.picture_bytes());
    } else {
        for (std::size_t y = 0; y < rows; ++y) std::memcpy(to + y * p.o.width, nv12.data() + y * stride, p.o.width);
    }
    b->Unlock();
    if (!good(send(p.to.writer.Get(), p.to.video, b, p.picture_bytes(), from, picture_time(p.o.rate, p.pictures + 1)), bad)) return false;
    ++p.pictures;
    return true;
}

bool Movie::sound(std::span<const float> samples, Bad& bad) {
    for (const float x : samples) {
        const float v = std::clamp(x, -1.0f, 1.0f) * 32767.0f;
        p_->block.push_back(static_cast<std::int16_t>(v < 0.0f ? v - 0.5f : v + 0.5f));
        if (p_->block.size() == BLOCK && !p_->send_sound(bad)) return false;
    }
    return true;
}

bool Movie::finish(Bad& bad) {
    Parts& p = *p_;
    if (!p.send_sound(bad) || !good(p.to.writer->Finalize(), bad)) return false;
    p.close();
    p.finished = true;
    return MoveFileExW(p.part.c_str(), p.path.c_str(), p.o.replace ? MOVEFILE_REPLACE_EXISTING : 0) || cannot_write(GetLastError(), bad);
}

}  // namespace film
