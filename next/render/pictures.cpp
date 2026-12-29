#include "render/pictures.h"

#include <algorithm>
#include <cstring>

#include "render/png.h"

namespace render {

namespace {

// Bytes ordered in a frame, or a third of all that waits if that is more: a film larger than usual gets there in time, and what comes in one
// go is still spread over several frames.
constexpr std::size_t FRAME_BYTES = 32u << 20;
constexpr std::size_t SPREAD = 3;
constexpr std::size_t SLICE_BYTES = 2u << 20;
// Slices on their way at a time.
constexpr std::size_t AFLOAT = 6;
constexpr std::uint64_t PATIENCE_NS = 5'000'000'000;

}  // namespace

bool Pictures::open() {
    if (!second_.open()) return false;
    carrier_ = std::thread([this] { carry(); });
    developer_ = std::thread([this] { develop(); });
    return true;
}

Pictures::~Pictures() {
    {
        const std::lock_guard hold(lock_);
        over_ = true;
    }
    news_.notify_one();
    exposed_.notify_one();
    if (carrier_.joinable()) carrier_.join();
    if (developer_.joinable()) developer_.join();
    // Now nobody reads what was lent.
    while (!lent_.empty()) lent_.pop();
    for (const Answer& a : answers_)
        if (std::none_of(live_.begin(), live_.end(), [&](const Texture& t) { return t.name == a.name; })) glDeleteTextures(1, &a.name);
    for (const Texture& t : live_)
        if (t.name) glDeleteTextures(1, &t.name);
}

const Pictures::Texture* Pictures::find(std::uint64_t id) const {
    for (const Texture& t : live_)
        if (t.id == id) return &t;
    return nullptr;
}

std::size_t Pictures::bytes() const {
    std::size_t n = 0;
    for (const Texture& t : live_) n += core::picture_bytes(t.picture, t.layout);
    return n;
}

void Pictures::drop(std::uint64_t id) {
    const auto at = std::find_if(live_.begin(), live_.end(), [&](const Texture& t) { return t.id == id; });
    if (at == live_.end()) return;
    // Not under the hands of whoever fills it.
    if (at->flying) {
        at->dead = true;
        return;
    }
    if (at->name) glDeleteTextures(1, &at->name);
    *at = live_.back();
    live_.pop_back();
}

void Pictures::clear() {
    for (std::size_t i = live_.size(); i--;) drop(live_[i].id);
}

void Pictures::fetch() {
    if (lent_.empty()) return;
    {
        const std::lock_guard hold(lock_);
        taken_.swap(answers_);
    }
    // They come in the order of what was sent.
    for (const Answer& a : taken_) {
        const core::Rows r = lent_.front().rows();
        out_ -= r.bytes.size();
        const auto t = std::find_if(live_.begin(), live_.end(), [&](const Texture& x) { return x.id == a.id; });
        if (t != live_.end()) {
            t->name = a.name;
            t->rows += r.rows;
            --t->flying;
            if (t->dead) drop(a.id);
        }
        lent_.pop();
    }
    taken_.clear();
}

bool Pictures::reclaim() {
    fetch();
    return lent_.empty();
}

void Pictures::trade(core::Lender& lender) {
    fetch();
    const std::size_t most = std::max(FRAME_BYTES, lender.waiting() / SPREAD);
    bool told = false;
    while (out_ < most) {
        auto piece = lender.piece(SLICE_BYTES);
        if (!piece) break;
        const core::Rows r = piece->rows();
        if (!r.first_row) live_.push_back({.id = r.picture.id, .picture = r.picture, .layout = r.layout, .colours = r.colours});
        for (Texture& t : live_)
            if (t.id == r.picture.id) ++t.flying;
        out_ += r.bytes.size();
        lent_.push(std::move(*piece));
        const std::lock_guard hold(lock_);
        orders_.push(Order{r});
        told = true;
    }
    if (told) news_.notify_one();
}

void Pictures::photograph(GLuint texture, std::uint32_t width, std::uint32_t height, void* after, std::function<void(std::string)> got) {
    busy_ = true;
    {
        const std::lock_guard hold(lock_);
        shot_ = {width, height, std::move(got), {}};
        orders_.push(Order{{}, texture, after});
    }
    news_.notify_one();
}

// From here on the sending thread's.

void* Pictures::mark() const {
    void* const m = gl_.FenceSync && gl_.ClientWaitSync && gl_.DeleteSync ? gl_.FenceSync(0x9117, 0) : nullptr;
    glFlush();
    return m;
}

// Waits until the graphics card has passed a mark, whichever context made it, and uses it up. False if that is not known.
bool Pictures::passed(void* m) const {
    if (!m) return false;
    const GLenum how = gl_.ClientWaitSync(m, 1, PATIENCE_NS);
    gl_.DeleteSync(m);
    // Passed before, or just now.
    return how == 0x911A || how == 0x911C;
}

void Pictures::carry() {
    second_.enter();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (gl_.BufferStorage && gl_.MapBufferRange) {
        // Memory that the graphics card reads by itself: written by us, mapped for good, seen without a flush.
        constexpr GLbitfield how = 0x2 | 0x40 | 0x80;
        gl_.GenBuffers(1, &dock_);
        gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, dock_);
        gl_.BufferStorage(stage::PIXEL_UNPACK_BUFFER, SLICE_BYTES * AFLOAT, nullptr, how);
        memory_ = static_cast<std::byte*>(gl_.MapBufferRange(stage::PIXEL_UNPACK_BUFFER, 0, SLICE_BYTES * AFLOAT, how));
        gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, 0);
    }
    std::unique_lock hold(lock_);
    while (!over_) {
        if (orders_.empty()) {
            if (afloat_.empty()) {
                news_.wait(hold);
                continue;
            }
            hold.unlock();
            land();
        } else {
            const Order o = orders_.front();
            orders_.pop();
            hold.unlock();
            obey(o);
        }
        hold.lock();
    }
    hold.unlock();
    // The graphics card is done with everything that was lent.
    glFinish();
    for (; !afloat_.empty(); afloat_.pop())
        if (afloat_.front().mark) gl_.DeleteSync(afloat_.front().mark);
    if (dock_) gl_.DeleteBuffers(1, &dock_);
    if (tray_) gl_.DeleteBuffers(1, &tray_);
    stage::Second::leave();
}

void Pictures::obey(const Order& o) {
    if (afloat_.size() == AFLOAT) land();
    if (o.texture) {
        // The two contexts do not wait for each other.
        if (!passed(o.after)) glFinish();
        if (!tray_) gl_.GenBuffers(1, &tray_);
        gl_.BindBuffer(stage::PIXEL_PACK_BUFFER, tray_);
        gl_.BufferData(stage::PIXEL_PACK_BUFFER, static_cast<std::ptrdiff_t>(std::size_t{shot_.width} * shot_.height * 4), nullptr, 0x88E1);
        glBindTexture(GL_TEXTURE_2D, o.texture);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl_.BindBuffer(stage::PIXEL_PACK_BUFFER, 0);
        afloat_.push(Afloat{0, 0, mark()});
        return;
    }
    const core::Rows& r = o.rows;
    const bool rgba = r.layout == core::Layout::Rgba;
    const GLsizei across = static_cast<GLsizei>(core::texels_across(r.picture, r.layout));
    auto at = std::find_if(begun_.begin(), begun_.end(), [&](const Answer& b) { return b.id == r.picture.id; });
    if (!r.first_row) {
        GLuint name = 0;
        glGenTextures(1, &name);
        glBindTexture(GL_TEXTURE_2D, name);
        // Colours fade out at the edge, as they always have in small pictures. Planes never get there.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        const GLsizei down = static_cast<GLsizei>(core::texels_down(r.picture, r.layout));
        const GLenum kind = rgba ? GL_RGBA8 : stage::R8;
        // A texture whose size can never change. Of the other sort NVIDIA's driver keeps a second copy in the computer's memory: 500 MB of them
        // in a show of photos.
        if (gl_.TexStorage2D)
            gl_.TexStorage2D(GL_TEXTURE_2D, 1, kind, across, down);
        else
            glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(kind), across, down, 0, rgba ? GL_RGBA : GL_RED, GL_UNSIGNED_BYTE, nullptr);
        // Some are never finished, because they were dropped halfway.
        if (begun_.size() >= 256) begun_.erase(begun_.begin());
        begun_.push_back({r.picture.id, name});
        at = begun_.end() - 1;
    } else {
        glBindTexture(GL_TEXTURE_2D, at->name);
    }
    const void* from = r.bytes.data();
    const bool docked = memory_ && r.bytes.size() <= SLICE_BYTES;
    if (docked) {
        const std::size_t slot = sent_ % AFLOAT * SLICE_BYTES;
        std::memcpy(memory_ + slot, from, r.bytes.size());
        from = reinterpret_cast<const void*>(slot);
        gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, dock_);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, static_cast<GLint>(r.first_row), across, static_cast<GLsizei>(r.rows), rgba ? GL_RGBA : GL_RED, GL_UNSIGNED_BYTE, from);
    if (docked) gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, 0);
    ++sent_;
    afloat_.push(Afloat{r.picture.id, at->name, mark()});
    if (r.first_row + r.rows == core::texels_down(r.picture, r.layout)) begun_.erase(at);
}

// Waits for the oldest that is on its way, and answers for it.
void Pictures::land() {
    const Afloat a = afloat_.front();
    afloat_.pop();
    if (!passed(a.mark)) glFinish();
    if (a.id) {
        const std::lock_guard hold(lock_);
        answers_.push_back({a.id, a.name});
        return;
    }
    Shot s = std::move(shot_);
    gl_.BindBuffer(stage::PIXEL_PACK_BUFFER, tray_);
    s.rgba.resize(std::size_t{s.width} * s.height * 4);
    gl_.GetBufferSubData(stage::PIXEL_PACK_BUFFER, 0, static_cast<std::ptrdiff_t>(s.rgba.size()), s.rgba.data());
    gl_.BindBuffer(stage::PIXEL_PACK_BUFFER, 0);
    {
        const std::lock_guard hold(lock_);
        dark_.push(std::move(s));
    }
    busy_ = false;
    exposed_.notify_one();
}

void Pictures::develop() {
    std::unique_lock hold(lock_);
    for (;;) {
        exposed_.wait(hold, [&] { return over_ || !dark_.empty(); });
        if (over_) return;
        const Shot s = std::move(dark_.front());
        dark_.pop();
        hold.unlock();
        s.got(png(s.width, s.height, s.rgba.data(), true));
        hold.lock();
    }
}

}  // namespace render
