#include "film/film.h"

#include <windows.h>

#include <algorithm>

#include "core/clock.h"
#include "entrain/entrain.h"
#include "film/mp4.h"
#include "film/nv12.h"
#include "film/wide.h"

namespace film {

namespace {

// Steps a second of the bank and the engine, at least.
constexpr std::uint32_t STEPS = 120;
// Pictures, clips and themes that have not moved at all for this long are not waited for any more.
constexpr std::uint64_t STUCK_NS = 60'000'000'000;
constexpr std::uint64_t SECOND = 1'000'000'000;

std::string spoilt(const std::string& film, const Bad& bad) {
    if (bad.kind == Bad::Kind::CannotWrite) {
        switch (bad.code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND: return "There is no folder for " + film + ".";
        case ERROR_ACCESS_DENIED: return film + " cannot be written: it is read-only, a folder, or not yours to change.";
        case ERROR_SHARING_VIOLATION: return film + " is open in another program.";
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS: return "Another " + film + " has come in the meantime. This one is beside it, as " + film + ".part.";
        }
    }
    return film + " was not made: " + bad.text() + ".";
}

class Camera {
public:
    Camera(const Plan& p, Studio& studio, Movie& movie, Planes& planes, const std::function<bool(std::uint64_t)>& stop)
        : p_(p), studio_(studio), movie_(movie), planes_(planes), stop_(stop), e_(studio.bank(), p.seed) {}

    // Films all of it. False, and why.
    bool roll(std::string& why);
    // Something never came.
    bool gave_up() const { return gave_up_; }

private:
    void serve();
    bool wait(std::uint64_t elapsed, std::uint64_t done);
    bool write();
    bool hear(std::uint64_t k);

    const Plan& p_;
    Studio& studio_;
    Movie& movie_;
    Planes& planes_;
    const std::function<bool(std::uint64_t)>& stop_;
    engine::Engine e_;
    entrain::Bed bed_{SAMPLE_RATE};
    std::vector<float> heard_;
    std::uint64_t played_ = 0;
    Patience patience_;
    bool gave_up_ = false;
    Bad bad_;
};

// Opens the patterns that the engine wants next.
void Camera::serve() {
    while (const auto o = e_.order()) {
        if (!o->pattern) continue;
        engine::Opened done = engine::open(*o, studio_.source(*o->pattern));
        e_.take(done);
    }
}

// Has the bank take a step of `elapsed` and waits until everything that the next moment needs is there. False: stop.
bool Camera::wait(std::uint64_t elapsed, std::uint64_t done) {
    for (;;) {
        if (studio_.ready(elapsed, e_)) {
            patience_ = {};
            return !stop_(done);
        }
        elapsed = 0;
        if (stop_(done)) return false;
        if (!patience_.lasts(core::now_ns(), studio_.progress())) return gave_up_ = true;
        studio_.wait();
    }
}

// The oldest picture on its way back from the graphics card goes into the film.
bool Camera::write() {
    return planes_.take([&](std::span<const std::uint8_t> nv12, std::size_t stride) { return movie_.picture(nv12, stride, bad_); });
}

// The sound that goes with picture `k`.
bool Camera::hear(std::uint64_t k) {
    const std::uint64_t n = samples(k, p_.fps);
    const std::span<float> all(heard_.data(), static_cast<std::size_t>(n * 2));
    // The end comes 10 ms early, for the drone to fade out in.
    const std::uint64_t fade = p_.seconds * SAMPLE_RATE - SAMPLE_RATE / 100;
    const auto loud = static_cast<std::size_t>(std::min(fade - std::min(fade, played_), n));
    bed_.fill(all.first(loud * 2));
    if (loud < n) {
        bed_.leave();
        bed_.fill(all.subspan(loud * 2));
    }
    played_ += n;
    return movie_.sound(all, bad_);
}

bool Camera::roll(std::string& why) {
    why.clear();
    e_.apply(studio_.show());
    e_.patterns(studio_.patterns());
    bed_.set(studio_.show().sound, false);
    heard_.resize((SAMPLE_RATE / p_.fps + 1) * 2);
    const std::uint32_t every = steps(p_.fps);
    const std::uint32_t rate = p_.fps * every;
    const std::uint64_t all = p_.pictures();
    std::uint64_t step = 0;
    const auto failed = [&] {
        why = spoilt(p_.film, bad_);
        return false;
    };
    bad_ = {Bad::Kind::Failed};
    for (std::uint64_t k = 0; k < all; ++k) {
        // The first picture is the start of the show, so that picture `k` is the same moment at any speed.
        for (std::uint32_t i = k == 0 ? 1 : every; i > 0; --i) {
            serve();
            const std::uint64_t from = step * SECOND / rate;
            ++step;
            if (!wait(step * SECOND / rate - from, k)) return false;
            e_.film({rate, 1});
        }
        const unsigned texture = studio_.draw(e_.scene());
        if (texture == 0 || !hear(k)) return failed();
        if (planes_.under_way() == Planes::DEPTH && !write()) return failed();
        planes_.put(texture);
    }
    while (planes_.under_way() > 0) {
        if (!write()) return failed();
    }
    return true;
}

}  // namespace

std::uint32_t steps(std::uint32_t fps) { return (STEPS + fps - 1) / fps; }

std::uint64_t samples(std::uint64_t k, std::uint32_t fps) { return (k + 1) * SAMPLE_RATE / fps - k * SAMPLE_RATE / fps; }

bool Patience::lasts(std::uint64_t now, std::uint64_t progress) {
    if (!begun_ || progress != seen_) {
        begun_ = true;
        seen_ = progress;
        since_ = now;
    }
    return now - since_ <= STUCK_NS;
}

bool make(const Plan& p, const Open& open, const std::function<bool(std::uint64_t)>& stop, std::vector<std::string>& notes, std::string& why) {
    if (!p.replace && GetFileAttributesW(wide_path(p.film).c_str()) != INVALID_FILE_ATTRIBUTES) {
        why = p.film + " is there already. Add \"replace\" to write over it.";
        return false;
    }
    const std::unique_ptr<Studio> studio = open(p, why);
    if (!studio) return false;
    const std::unique_ptr<Planes> planes = Planes::open(p.width, p.height, why);
    if (!planes) return false;
    Bad bad;
    const std::unique_ptr<Movie> movie =
        Movie::open(p.film, {.width = planes->width(), .height = planes->height(), .rate = {p.fps, 1}, .quality = p.quality, .replace = p.replace}, bad);
    if (!movie) {
        why = spoilt(p.film, bad);
        return false;
    }
    Camera camera(p, *studio, *movie, *planes, stop);
    if (!camera.roll(why)) return false;
    if (!movie->finish(bad)) {
        why = spoilt(p.film, bad);
        return false;
    }
    notes = studio->notes();
    if (camera.gave_up()) notes.insert(notes.begin(), "Something did not load within a minute, and the film went on without it");
    return true;
}

}  // namespace film
