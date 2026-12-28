#include "themes/parts.h"

#include <cassert>
#include <cmath>

namespace themes {

uint32_t Fit::side(uint32_t w, uint32_t h, float each) const {
    if (w == 0 || h == 0) return std::max(width, height);
    const auto across = static_cast<float>(std::max(w, h));
    const float count = static_cast<float>(w) * static_cast<float>(h), whole = count * each;
    const float screen = std::min(static_cast<float>(width) / static_cast<float>(w), static_cast<float>(height) / static_cast<float>(h));
    const float fit = std::min(screen, 1.0f), full = std::min(screen * grow, 1.0f);
    const float bytes = std::max(static_cast<float>(want), std::min(whole * fit * fit, static_cast<float>(cap)));
    const float scale = std::min({full, std::sqrt(bytes / whole), std::sqrt(static_cast<float>(pixels) / count)});
    return static_cast<uint32_t>(std::max(std::ceil(across * scale - 0.01f), 1.0f));
}

uint64_t Said::name_of(std::string_view line) {
    uint64_t h = 0xcbf2'9ce4'8422'2325;
    for (const char c : line) h = (h ^ static_cast<uint8_t>(c)) * 0x100'0000'01b3;
    return h | 1;
}

size_t Said::next(const std::vector<std::string>& lines, const Recent& other, Rng& rng) {
    const size_t n = lines.size(), gap = apart(n);
    std::optional<size_t> good;
    // At least one line in four will do, unless a file repeats itself.
    for (int tries = 0; tries < 32; ++tries) {
        const size_t i = rng.below(n);
        const uint64_t name = name_of(lines[i]);
        if (recent.holds(name, gap)) continue;
        good = i;
        if (!other.holds(name, gap)) break;
    }
    const size_t i = good ? *good : rng.below(n);
    recent.add(name_of(lines[i]));
    return i;
}

bool Theme::drawable() const {
    if (!pictures.empty() || !clips.empty()) return true;
    return given && std::any_of(given->words.begin(), given->words.end(), [](const auto& w) { return !w.lines.empty(); });
}

uint64_t Theme::bytes() const {
    uint64_t sum = 0;
    for (const Resident& r : resident) sum += weight_of(r.picture);
    return sum;
}

void Theme::refresh() {
    for (Source& s : pictures) s.misses = 0;
    clips_spent = false;
    barren = false;
}

// Outbox

Picture Outbox::send(uint32_t thread, const Pixels& p) {
    ++last_id;
    const Picture picture{thread == 0 ? last_id : last_id | FRAME, p.width, p.height};
    uploads.push_back({picture, p, thread});
    waiting += p.bytes();
    return picture;
}

void Outbox::retire(const Picture& p, uint64_t bytes) {
    if (p.id == 0) return;
    const auto u = std::find_if(uploads.begin(), uploads.end(), [&](const Upload& x) { return x.picture.id == p.id; });
    if (u != uploads.end()) {
        const auto i = static_cast<size_t>(u - uploads.begin());
        if (u->cut == 0) return free(i);
        // Somebody may be copying from it.
        u->dead = true;
        if (u->placed == u->cut) free(i);
    }
    retired.push_back({p.id, bytes});
}

// The pixels of upload `i` are done with.
void Outbox::free(size_t i) {
    const Upload u = uploads[i];
    uploads.erase(uploads.begin() + static_cast<std::ptrdiff_t>(i));
    waiting -= u.pixels.bytes();
    tell(u.thread, job::Free{u.pixels.at});
}

core::Rows Outbox::cut(size_t i, size_t most) {
    Upload& u = uploads[i];
    const size_t row = core::row_bytes(u.picture, u.pixels.layout);
    const auto rows = static_cast<uint32_t>(std::clamp<size_t>(most / row, 1, u.rows() - u.cut));
    if (u.cut == 0) on_card += u.pixels.bytes();
    const core::Rows r{u.picture, u.cut, rows, std::as_bytes(std::span(u.pixels.at + u.cut * row, rows * row)), u.pixels.layout, u.pixels.colours};
    u.cut += rows;
    ++lent;
    return r;
}

void Outbox::placed(uint64_t id, uint32_t rows) {
    for (size_t i = 0; i < uploads.size(); ++i) {
        Upload& u = uploads[i];
        if (u.picture.id != id) continue;
        --lent;
        u.placed += rows;
        const bool all = u.placed == u.rows();
        if (all && !u.dead) landed.push_back(id);
        if (all || (u.dead && u.placed == u.cut)) free(i);
        return;
    }
    // Another bank's piece.
    assert(false);
}

void Outbox::drops(std::span<const uint64_t> held, std::vector<uint64_t>& out) {
    // Textures given up in one frame. Deleting many at once can hold it up.
    constexpr size_t DROPS = 4;
    size_t left = 0, gone = 0;
    shown = 0;
    for (const Retired r : retired) {
        const bool stays = std::find(held.begin(), held.end(), r.id) != held.end();
        shown += stays;
        if (stays || gone == DROPS) {
            retired[left++] = r;
        } else {
            out.push_back(r.id);
            on_card -= r.bytes;
            ++gone;
        }
    }
    retired.resize(left);
}

// Reels

namespace {

// Fewest frames kept for the clip that plays, whatever they weigh, and most, however little.
constexpr uint64_t FEWEST = 3, MOST = 600;
// Frames a clip has to have before it starts.
constexpr uint64_t START = 2;
// From asking for a frame until it is on the graphics card, in seconds, with something to spare: it is asked for in one refresh, decoded,
// handed on in the next, and there in the one after.
constexpr float ROUND_TRIP = 0.1f;
// Frames asked of a thread at once. More would only wait in main memory.
constexpr size_t BATCH = 4;
// How far ahead a long clip is decoded, in seconds.
constexpr float AHEAD = 0.4f;
// A tick shows one frame at most, so this only stops a nonsense delay walking a whole clip.
constexpr int MAX_STEPS = 8;
constexpr float MIN_DELAY = 0.004166667f;

// Frames that have to be ahead so that none comes late, for a clip whose frames last `delay` seconds.
uint64_t lead(float delay) { return std::clamp<uint64_t>(static_cast<uint64_t>(std::ceil(ROUND_TRIP / std::max(MIN_DELAY, delay))), START, 8); }

}  // namespace

bool Track::ready() const {
    switch (state) {
        case State::Running: return landed() >= START;
        case State::Whole: return !shots.empty() && landed() == shots.size();
        default: return false;
    }
}

void Track::retire(Outbox& out) {
    for (const Shot& s : shots) out.retire(s.picture, s.bytes);
    if (state == State::Running) out.tell(thread(), job::Stop{number});
    // The list keeps its room.
    std::vector<Shot> empty = std::move(shots);
    empty.clear();
    const uint32_t n = number, e = epoch + 1;
    *this = {};
    number = n;
    epoch = e;
    shots = std::move(empty);
}

void Reel::clear(Outbox& out) {
    for (Track& t : tracks) if (t.state != State::Idle) t.retire(out);
    time_ = 0;
    waits_ = passed = ending = false;
}

bool Reel::install(uint32_t theme, bool change, Outbox& out) {
    const Track& now = playing();
    const bool due = now.shots.empty() || now.theme != theme || now.stale || (change && passed);
    if (!due || next().theme != theme || !next().ready()) return false;
    playing().retire(out);
    on = 1 - on;
    time_ = 0;
    waits_ = passed = false;
    unsent = 0;
    // A short one may be all here before it starts, and nobody will tell of its end again.
    ending = playing().state == State::Whole;
    return true;
}

bool Reel::advance(float seconds, Outbox& out) {
    Track& t = playing();
    if (t.shots.empty()) return false;
    time_ += seconds;
    for (int step = 0; step < MAX_STEPS; ++step) {
        const size_t n = t.shots.size();
        const float delay = std::max(MIN_DELAY, t.shots[t.at].delay);
        // Sums of ticks fall a hair short of the delay they add up to.
        if (time_ < delay - 0.0001f) return step > 0;
        const size_t then = t.at + 1 < n ? t.at + 1 : t.state == State::Whole ? 0 : n;
        if (then == n || !t.shots[then].on) {
            if (!waits_) {
                ++late;
                if (then < n || t.asked == 0) ++unsent;
            }
            waits_ = true;
            // So that the frame, in whichever tick it comes, is then shown for its full time.
            time_ = delay - seconds;
            return step > 0;
        }
        waits_ = false;
        if (t.shots[then].first) passed = true;
        if (t.complete) {
            t.at = then;
        } else {
            out.retire(t.shots[t.at].picture, t.shots[t.at].bytes);
            t.shots.erase(t.shots.begin());
        }
        time_ = std::max(0.0f, time_ - delay);
    }
    // A stall of many frames is not made up for.
    time_ = 0;
    return true;
}

void Reel::queue(uint32_t theme, uint32_t file, uint32_t rev, std::string path, const Fit& fit, Outbox& out) {
    Track& t = next();
    t.retire(out);
    t.state = State::Running;
    t.theme = theme;
    t.file = file;
    t.rev = rev;
    out.tell(t.thread(), job::Open{t.number, t.epoch, std::move(path), fit});
}

uint64_t Reel::wants() const {
    const Track& t = playing();
    return t.shots.empty() ? 0 : t.weight * (lead(t.shots[t.at].delay) + 1);
}

void Reel::feed(bool seen, uint64_t share, uint64_t& spare, Outbox& out) {
    // The clip that plays goes first only while it might run dry.
    if (feed_track(on, seen, share, spare, out)) feed_track(1 - on, false, share, spare, out);
}

// Answers whether the track has at least half of what it wants.
bool Reel::feed_track(size_t i, bool seen, uint64_t share, uint64_t& spare, Outbox& out) {
    Track& t = tracks[i];
    if (t.state != State::Running) return true;
    const uint64_t weight = std::max<uint64_t>(t.weight, 1);
    // Until the first has come nobody knows how large they are.
    uint64_t room = 1;
    if (const size_t n = t.shots.size(); n > 0) {
        const float delay = t.shots[t.at].delay;
        if (seen) {
            room = std::clamp(share / weight, FEWEST, MOST);
            // The whole of it will not fit: from here on only what is ahead is kept. One that has just as many frames as there is room for
            // does fit, but that shows only when one more is asked for.
            if (t.complete && (n > room || t.count > room)) {
                for (size_t k = 0; k < t.at; ++k) out.retire(t.shots[k].picture, t.shots[k].bytes);
                t.shots.erase(t.shots.begin(), t.shots.begin() + static_cast<std::ptrdiff_t>(t.at));
                t.at = 0;
                t.complete = false;
            }
            room = std::clamp<uint64_t>(t.at + static_cast<uint64_t>(AHEAD / std::max(MIN_DELAY, delay)) + 1, FEWEST, t.complete ? room + 1 : room);
        } else {
            room = std::clamp(share / 4 / weight, START, lead(delay));
        }
    }
    const uint64_t have = t.shots.size() + t.asked;
    if (have >= room) return true;
    const uint64_t most = seen ? BATCH : 1;
    uint64_t count = std::min(room - have, most - std::min<uint64_t>(most, t.asked));
    // One frame always, or nothing would ever move; but not while there is one that waits to be sent.
    const bool idle = t.asked == 0 && t.landed() == t.shots.size();
    while (count > 1 && count * weight > spare) --count;
    if (count > 0 && (count * weight <= spare || idle)) {
        t.asked += count;
        spare -= std::min(spare, count * weight);
        out.tell(t.thread(), job::More{t.number, t.epoch, static_cast<uint32_t>(count), seen});
    }
    return have * 2 >= room;
}

void Reel::receive(const done::Frame& f, Outbox& out) {
    Track& t = tracks[f.track % 2];
    if (t.epoch != f.epoch || t.state != State::Running) return out.tell(f.track / 2 + 1, job::Free{f.pixels.at});
    const Picture picture = out.send(f.track / 2 + 1, f.pixels);
    t.weight = f.pixels.bytes();
    t.pixels = uint64_t{picture.width} * picture.height;
    t.count = f.count;
    t.asked -= std::min<size_t>(t.asked, 1);
    t.shots.push_back({picture, t.weight, f.delay, t.begins});
    t.begins = false;
}

bool Reel::land(uint64_t id) {
    for (Track& t : tracks) for (Shot& s : t.shots) if (s.picture.id == id) return s.on = true;
    return false;
}

void Reel::ended(uint32_t track, uint32_t epoch, Outbox& out) {
    Track& t = tracks[track % 2];
    if (t.epoch != epoch || t.state != State::Running) return;
    t.begins = true;
    if (&t == &playing()) ending = true;
    if (t.complete) {
        t.state = State::Whole;
        t.asked = 0;
        out.tell(track / 2 + 1, job::Stop{track});
    } else {
        out.tell(track / 2 + 1, job::Again{track, epoch});
    }
}

std::optional<std::pair<uint32_t, uint32_t>> Reel::broke(uint32_t track, uint32_t epoch, Outbox& out) {
    Track& t = tracks[track % 2];
    if (t.epoch != epoch || t.state != State::Running) return std::nullopt;
    const std::pair file(t.file, t.rev);
    if (&t == &playing() && !t.shots.empty()) {
        t.state = State::Whole;
        t.asked = 0;
        t.stale = true;
        // It goes round what there is.
        t.complete = true;
        out.tell(track / 2 + 1, job::Stop{track});
    } else {
        t.retire(out);
    }
    return file;
}

uint64_t Reel::needs() const { return std::max(bytes(), playing().weight * FEWEST + next().weight * START); }

bool Reel::dry() const {
    const Track& t = playing();
    if (t.shots.empty() || t.state != State::Running) return false;
    return t.at + 1 >= t.shots.size() || !t.shots[t.at + 1].on;
}

}  // namespace themes
