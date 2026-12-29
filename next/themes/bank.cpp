#include "themes/themes.h"

#include <cassert>

namespace themes {

namespace {

constexpr uint64_t SECOND = 1'000'000'000;
// Each side has one picture replaced this often.
constexpr uint64_t SWAP_NS = 1'280'000'000;
// A screen's worth of pictures is not made smaller than this many of them need.
constexpr uint64_t FEW = 6;
// Pictures being read, decoded or sent at once.
constexpr size_t LOADS = 2;
// Files of a changed list taken in during one frame, and while there is nothing to see yet.
constexpr size_t TAKEN = 512, TAKEN_AT_ONCE = 20'000;
// How long to wait for the rest of the folder before choosing the first themes from what is known.
constexpr uint64_t PATIENCE_NS = 40'000'000;
// A clip nothing has asked for in this many seconds stands still and is not decoded.
constexpr float FORGOTTEN = 4;
// One of a theme that is no longer on that side is given up after this many: the pattern has gone on to other things.
constexpr float GONE = 0.5f;
// Frames of one clip that may be sent too late before the next clips are made smaller; and the size, in pixels, that stays.
constexpr uint64_t UNSENT = 8, FULL_HD = 1920 * 1080;
// Pictures this urgent or less wait while there is no room for them.
constexpr uint32_t PATIENT = 40;
// Before a file that could not be read is tried again.
constexpr uint64_t RETRY_NS = 10 * SECOND;

// How much larger than fitted to the screen a picture gets, at the depth in the middle of what the built-in patterns use.
float magnification(float zoom) { return std::min(1.0f / (1.0f - 0.6f * std::clamp(zoom, 0.0f, 1.0f)), 2.0f); }

// As the folder's keeper compares them.
bool same_name(std::string_view a, std::string_view b) {
    const auto plain = [](char c) { return c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return plain(x) == plain(y); });
}

const uint32_t* rev_in(const std::vector<std::pair<uint32_t, uint32_t>>& found, uint32_t file) {
    for (const auto& f : found) if (f.first == file) return &f.second;
    return nullptr;
}

template <class T, class Is>
T* find(std::vector<T>& all, Is is) {
    const auto i = std::find_if(all.begin(), all.end(), is);
    return i == all.end() ? nullptr : &*i;
}

template <class T>
void remove_at(std::vector<T>& all, const T* what) { all.erase(all.begin() + (what - all.data())); }

// The first that has been seen, or the first.
size_t oldest_seen(const Theme& t) {
    const auto i = std::find_if(t.resident.begin(), t.resident.end(), [](const Resident& r) { return r.seen; });
    return i == t.resident.end() ? 0 : static_cast<size_t>(i - t.resident.begin());
}

}  // namespace

Memory Memory::of(uint64_t ram, uint64_t video) {
    uint64_t graphics = std::clamp<uint64_t>(ram / 12, 96 * MB, 768 * MB);
    if (video > 0) graphics = std::max<uint64_t>(std::min(graphics, video / 2), 96 * MB);
    return {graphics, std::clamp<uint64_t>(ram / 32, 48 * MB, 128 * MB), std::clamp<uint64_t>(ram / 8, 192 * MB, 512 * MB)};
}

Bank::Bank(Options o)
    : root_(std::move(o.root)), width_(std::max(o.width, 1u)), height_(std::max(o.height, 1u)), grow_(magnification(core::Show{}.zoom)), memory_(o.memory),
      system_font_(std::move(o.system_font)), film_(o.film), rng_(o.seed), lots_(o.seed ^ 0x9e37'79b9'7f4a'7c15), typical_(fitted()),
      tick_(1.0f / static_cast<float>(core::Show{}.fps)) {
    out_.last_id = o.after;
}

void Bank::resize(uint32_t width, uint32_t height) {
    width_ = std::max(width, 1u);
    height_ = std::max(height, 1u);
    frame_limit_ = UINT64_MAX;
}

// Changes

void Bank::apply(const core::catalog::Update& u) {
    more_ = u.more;
    if (u.show) adopt(*u.show);
    for (const uint32_t id : u.gone) {
        for (Incoming& i : incoming_) if (i.theme->id == id) out_.tell(0, job::Forget{std::move(i.theme)});
        std::erase_if(incoming_, [](const Incoming& i) { return !i.theme; });
        if (Theme* t = at(id)) t->gone = true;
        note_count_ += std::erase_if(bad_, [&](const Bad& x) { return x.home == id; }) > 0;
        unsettled_ = true;
    }
    for (const auto& t : u.themes) {
        Incoming n{t, t->pictures.size(), t->clips.size(), {}, {}, {}};
        if (Incoming* old = find(incoming_, [&](const Incoming& i) { return i.theme->id == t->id; })) {
            out_.tell(0, job::Forget{std::move(old->theme)});
            *old = std::move(n);
        } else {
            incoming_.push_back(std::move(n));
        }
    }
    if (first_seen_ == 0 && !incoming_.empty()) first_seen_ = now_;
}

void Bank::adopt(const core::Show& s) {
    tick_ = 1.0f / static_cast<float>(std::max(s.fps, 1u));
    grow_ = magnification(s.zoom);
    if (s.words.say != say_) {
        say_ = s.words.say;
        said_.reset();
    }
    if (s.themes == settings_) return;
    settings_ = s.themes;
    for (Theme& t : themes_) if (t.given) t.mix = mix_for(t.given->name);
    unsettled_ = true;
}

// What the settings give a theme, without `only`: that is about which themes come up, not about what an heir is made of.
uint32_t Bank::mix_for(std::string_view name) const {
    const core::Theme* found = nullptr;
    for (const auto& [n, t] : settings_) {
        if (n == name) {
            found = &t;
            break;
        }
        if (!found && same_name(n, name)) found = &t;
    }
    return found && found->on ? std::max(found->weight, 1u) : 1;
}

size_t Bank::place(uint32_t id) const {
    return static_cast<size_t>(std::lower_bound(themes_.begin(), themes_.end(), id, [](const Theme& t, uint32_t x) { return t.id < x; }) - themes_.begin());
}

Theme* Bank::at(uint32_t id) {
    const size_t i = place(id);
    return i < themes_.size() && themes_[i].id == id ? &themes_[i] : nullptr;
}

// A part of the work left by `apply`.
void Bank::take_in() {
    size_t left = slots_[0] == NONE ? TAKEN_AT_ONCE : TAKEN;
    std::vector<uint32_t> wanted;
    while (left > 0 && !incoming_.empty()) {
        Incoming& in = incoming_.front();
        // The files in use, which are the only ones whose change matters now.
        wanted.clear();
        if (const Theme* t = at(in.theme->id)) for (const Resident& r : t->resident) wanted.push_back(r.file);
        for (const Reel& r : reels_) for (const Track& t : r.tracks) if (t.state != State::Idle && t.theme == in.theme->id) wanted.push_back(t.file);
        --left;
        // Puts files with the others from their folder. False when `left` ran out first.
        const auto sort = [&](const std::vector<core::catalog::File>& from, size_t& todo, std::vector<Source>& to) {
            for (; todo > 0 && left > 0; --todo, --left) {
                const core::catalog::File& f = from[todo - 1];
                if (std::find(wanted.begin(), wanted.end(), f.id) != wanted.end()) in.found.emplace_back(f.id, f.rev);
                Source* s = !to.empty() && to.back().home == f.home ? &to.back() : find(to, [&](const Source& x) { return x.home == f.home; });
                if (!s) {
                    s = &to.emplace_back();
                    s->home = f.home;
                }
                s->entries.push_back({f.id, f.rev, static_cast<uint32_t>(todo - 1)});
            }
            return todo == 0;
        };
        if (!sort(in.theme->pictures, in.pictures_left, in.pictures) || !sort(in.theme->clips, in.clips_left, in.clips)) return;
        Incoming ready = std::move(in);
        incoming_.erase(incoming_.begin());
        install(std::move(ready));
    }
}

// Puts a theme's new lists in place of the old ones.
void Bank::install(Incoming n) {
    const uint32_t id = n.theme->id;
    const size_t i = place(id);
    if (i == themes_.size() || themes_[i].id != id) themes_.emplace(themes_.begin() + static_cast<std::ptrdiff_t>(i))->id = id;
    Theme& t = themes_[i];
    // What was shown lately is still to be kept apart.
    const auto remember = [](std::vector<Source>& now, std::vector<Source>& old) {
        for (Source& s : now) if (const Source* o = find(old, [&](const Source& x) { return x.home == s.home; })) s.recent = o->recent;
        old = std::move(now);
    };
    remember(n.pictures, t.pictures);
    remember(n.clips, t.clips);
    std::vector<Said> said;
    for (const auto& w : n.theme->words) {
        const Said* o = find(t.said, [&](const Said& x) { return x.home == w.home; });
        said.push_back({w.home, o ? o->recent : Recent{}});
    }
    t.said = std::move(said);
    if (t.given) out_.tell(0, job::Forget{std::move(t.given)});
    t.given = std::move(n.theme);
    t.weight = t.given->weight;
    t.mix = mix_for(t.given->name);
    t.gone = false;
    t.refresh();
    // Its own files are all here, so what is known of others, or of other revisions, is out of date.
    const auto listed = [&](const Bad& x) {
        for (const auto* all : {&t.pictures, &t.clips}) {
            for (const Source& s : *all) if (s.home == id) for (const Entry& e : s.entries) if (e.id == x.file && e.rev == x.rev) return true;
        }
        return false;
    };
    note_count_ += std::erase_if(bad_, [&](const Bad& x) { return x.home == id && !listed(x); }) > 0;
    for (size_t k = 0; k < t.resident.size();) {
        if (const uint32_t* rev = rev_in(n.found, t.resident[k].file)) {
            t.resident[k].stale = *rev != t.resident[k].rev;
            ++k;
        } else {
            unload(t, k);
        }
    }
    for (Reel& r : reels_) {
        for (Track& x : r.tracks) {
            if (x.state == State::Idle || x.theme != id) continue;
            if (const uint32_t* rev = rev_in(n.found, x.file); rev && *rev == x.rev) continue;
            if (&x == &r.playing()) x.stale = true;
            else x.retire(out_);
        }
    }
    unsettled_ = true;
}

std::string Bank::under_root(const std::string& path) const {
    return root_.empty() || root_.back() == '/' ? root_ + path : root_ + "/" + path;
}

// Forgets picture `k` of a theme. The texture goes unless another theme holds the same.
void Bank::unload(Theme& t, size_t k) {
    const Picture p = t.resident[k].picture;
    t.resident.erase(t.resident.begin() + static_cast<std::ptrdiff_t>(k));
    for (Source& s : t.pictures) s.misses = 0;
    for (const Theme& o : themes_) for (const Resident& r : o.resident) if (r.picture.id == p.id) return;
    out_.retire(p, weight_of(p));
}

// Which themes

// By lot over the themes' weights, and never `last` if there is another.
uint32_t Bank::pick(uint32_t last) {
    if (brought_ != NONE && brought_ != last) {
        if (const Theme* t = at(brought_); t && t->usable()) return brought_;
        brought_ = NONE;
    }
    const auto i = by_lot(themes_.size(), lots_, [&](size_t k) -> uint64_t { return themes_[k].usable() && themes_[k].id != last ? themes_[k].weight : 0; });
    if (i) return themes_[*i].id;
    const Theme* t = at(last);
    return t && t->usable() ? last : NONE;
}

bool Bank::bring(std::string_view name) {
    Theme* t = find(themes_, [&](const Theme& x) { return x.given && x.given->name == name; });
    if (!t || t->gone || t->barren || !t->drawable() || slots_[1] == t->id) return false;
    brought_ = t->id;
    t->brought = true;
    // What was to come next, by lot or by another wish, gives way.
    if (slots_[0] != NONE) put(NEXT, brought_);
    unsettled_ = true;
    return true;
}

bool Bank::repeats() const {
    // Only one comes up by itself, so it comes after one that was brought in, whatever is beside it.
    return slots_[NEXT] == slots_[1] && std::count_if(themes_.begin(), themes_.end(), [](const Theme& t) { return t.usable() && t.weight > 0; }) > 1;
}

void Bank::arrived() {
    if (slots_[0] == brought_ || slots_[1] == brought_) brought_ = NONE;
}

// Fills the slots, and replaces themes that have been switched off or are gone.
void Bank::settle() {
    if (slots_[0] == NONE) {
        const bool waited = first_seen_ > 0 && now_ - first_seen_ >= PATIENCE_NS;
        if (!incoming_.empty() || (more_ && !waited)) return;
        uint32_t last = NONE;
        for (uint32_t& s : slots_) s = last = pick(last);
        arrived();
        unsettled_ = false;
        return;
    }
    if (unsettled_) {
        unsettled_ = false;
        const size_t count = usable();
        // With nothing to go to, what there is stays.
        if (count == 0) return;
        // It must differ from the side that stays.
        const uint32_t beside = good(1) ? slots_[1] : slots_[0];
        if ((count > 1 && slots_[NEXT] == beside) || !good(NEXT)) put(NEXT, pick(beside));
        // Themes that are gone and not on screen any more.
        std::erase_if(themes_, [&](Theme& t) {
            if (!t.gone || is_on(t.id)) return false;
            if (t.given) out_.tell(0, job::Forget{std::move(t.given)});
            return true;
        });
    }
    for (size_t s = 0; s < 2; ++s) {
        if (good(s) || !good(NEXT) || !next_is_ready()) continue;
        // It takes the place of the one that has to go. The other side is left alone.
        const size_t free = spare_reel(s);
        reel_of_[s] = reel_of_[NEXT];
        reel_of_[NEXT] = free;
        const uint32_t old = slots_[s];
        slots_[s] = slots_[NEXT];
        arrived();
        slots_[NEXT] = pick(slots_[s]);
        clear_reels();
        leave(old);
        unsettled_ = true;
        return;
    }
}

void Bank::put(size_t slot, uint32_t theme) {
    const uint32_t old = slots_[slot];
    if (old == theme) return;
    slots_[slot] = theme;
    reels_[reel_of_[slot]].clear(out_);
    leave(old);
}

// An empty reel for the theme that comes next, once the one in slot `leaving` has gone. Two slots and two sides keep theirs, so one of the five
// is always free.
size_t Bank::spare_reel(size_t leaving) {
    for (size_t r = 0; r < REELS; ++r) {
        if (in_use(r) && (reel_of_[leaving] != r || watched(r))) continue;
        reels_[r].clear(out_);
        return r;
    }
    assert(false);
    return 0;
}

// Lets go of what no slot has and no side shows any more; and of a leaving theme, the clip that was to follow.
void Bank::clear_reels() {
    for (size_t r = 0; r < REELS; ++r) {
        if (!in_use(r)) reels_[r].clear(out_);
        else if (!in_slots(r)) reels_[r].drop_next(out_);
    }
}

// Unloads a theme that has no slot any more.
void Bank::leave(uint32_t id) {
    if (id == NONE || is_on(id)) return;
    Theme* t = at(id);
    if (!t) return;
    t->brought = false;
    while (!t->resident.empty()) unload(*t, 0);
    // One that left because nothing of it can be shown stays out until something of it changes.
    const bool barren = t->barren;
    t->refresh();
    t->barren = barren;
}

// The next theme is ready to be shown.
bool Bank::next_is_ready() const {
    const Theme* t = in_slot(NEXT);
    if (!t) return false;
    const bool pictures = settled(*t) || (!t->resident.empty() && is_full(*t));
    return pictures && (t->clips.empty() || t->clips_spent || reels_[reel_of_[NEXT]].can_play(t->id));
}

// The alternate theme becomes the primary, and the next one the alternate. When to is not for the bank to say.
core::Turned Bank::change_themes() {
    if (usable() < 2 || slots_[0] == NONE) return more_ || !incoming_.empty() ? core::Turned::Loading : core::Turned::Alone;
    if (repeats() || !next_is_ready()) return core::Turned::Loading;
    const size_t free = spare_reel(0);
    reel_of_ = {reel_of_[1], reel_of_[NEXT], free};
    const uint32_t old = slots_[0];
    slots_ = {slots_[1], slots_[NEXT], NONE};
    arrived();
    slots_[NEXT] = pick(slots_[1]);
    clear_reels();
    leave(old);
    unsettled_ = true;
    return core::Turned::Changed;
}

// Loading

// Bytes on the graphics card for each slot. A theme in two slots has both. Two pictures' worth is kept back for new ones, which come before those
// they replace have gone.
uint64_t Bank::share() const {
    uint64_t spare = 0;
    for (size_t s = 0; s < 3; ++s) if (const Theme* t = in_slot(s); t && !t->pictures.empty()) spare = std::min<uint64_t>(typical_ * 2, memory_.graphics / 4);
    return (memory_.graphics - spare) / 3;
}

// Bytes a theme may have in pictures: its share, less what clips take of it, in slots that need any. The next theme waits for the room that movies
// of the last still take.
uint64_t Bank::room(const Theme& t) const {
    uint64_t bytes = 0;
    const uint64_t each = share();
    for (size_t s = 0; s < 3; ++s) {
        if (slots_[s] != t.id) continue;
        uint64_t taken = reels_[reel_of_[s]].needs();
        if (s == NEXT) for (size_t r = 0; r < REELS; ++r) if (!in_slots(r)) taken += reels_[r].needs();
        bytes += each - std::min(each, taken);
    }
    return bytes;
}

size_t Bank::loading_for(uint32_t theme) const {
    return static_cast<size_t>(std::count_if(loads_.begin(), loads_.end(), [&](const Load& l) { return l.theme == theme && !l.swap; }));
}

bool Bank::is_full(const Theme& t) const {
    const size_t n = t.resident.size();
    return n >= MOST_PICTURES || (n >= 2 && (t.bytes() + typical_ > room(t) || is_crowded()));
}

// Another picture would not fit on the graphics card with what is there and on its way, whatever theme it is of. Loading it all the same would only
// drive out another, over and over.
bool Bank::is_crowded() const {
    uint64_t sum = out_.on_card + typical_;
    for (const Upload& u : out_.uploads) if (u.cut == 0 && u.thread == 0) sum += u.pixels.bytes();
    for (const Load& l : loads_) if (l.picture.id == 0 && !l.swap) sum += typical_;
    return sum > limit();
}

// Bytes on the graphics card from which new pictures wait: the next frames of the clips will want in as well.
uint64_t Bank::limit() const {
    uint64_t frame = 0;
    for (const Reel& r : reels_) for (const Track& t : r.tracks) frame = std::max(frame, t.weight);
    return memory_.graphics - std::min<uint64_t>(memory_.graphics, frame * 4);
}

bool Bank::is_bad(uint32_t file, uint32_t rev) const {
    return std::any_of(bad_.begin(), bad_.end(), [&](const Bad& x) { return x.file == file && x.rev == rev; });
}

Fit Bank::fit(uint64_t share, uint64_t many, uint64_t few) const { return {width_, height_, grow_, share / many, share / few}; }

// Frames that were decoded in time and not sent in time say that this computer cannot send as much. The clips that are opened from then on are half as
// wide and high, if they are larger than 1920x1080.
void Bank::ease(Reel& reel) {
    if (reel.unsent < UNSENT) return;
    reel.unsent = 0;
    const uint64_t frame = reel.playing().pixels, limit = std::max(frame / 4, FULL_HD);
    if (frame <= FULL_HD || limit >= frame_limit_) return;
    frame_limit_ = limit;
    // Those that nobody sees yet are opened anew, and a theme's only clip can be followed by itself.
    for (size_t i = 0; i < REELS; ++i) {
        Reel& r = reels_[i];
        if (!watched(i) && r.playing().pixels > limit) r.clear(out_);
        if (r.next().pixels == 0 || r.next().pixels > limit) r.drop_next(out_);
    }
    for (Theme& t : themes_) t.clips_spent = false;
}

// Has the most needed picture loaded.
void Bank::load() {
    if (loads_.size() >= (film_ ? 1 : LOADS)) return;
    // The next frame of a clip needs the room more, unless there is nothing to look at yet.
    const uint64_t ahead = out_.waiting + coming();
    if (ahead > 0 && ahead + typical_ * (loads_.size() + 1) > memory_.main) {
        for (const Theme& t : themes_) if (!t.resident.empty()) return;
    }
    // A file that has changed.
    for (size_t s = 0; s < 3; ++s) {
        const Theme* t = in_slot(s);
        if (!t) continue;
        for (const Resident& r : t->resident) {
            if (!r.stale || std::any_of(loads_.begin(), loads_.end(), [&](const Load& l) { return l.file == r.file; })) continue;
            for (const Source& source : t->pictures) {
                if (source.home != r.home) continue;
                for (const Entry& e : source.entries) if (e.id == r.file && !is_bad(e.id, e.rev)) return start_load(*t, r.home, e, true);
            }
        }
    }
    // The theme with the fewest, the next one after the two on screen.
    Theme* best = nullptr;
    size_t least = SIZE_MAX;
    for (size_t s = 0; s < 3; ++s) {
        Theme* t = in_slot(s);
        if (!t || t->pictures.empty() || t->spent() || is_full(*t)) continue;
        const size_t n = t->resident.size() + loading_for(t->id) + (s == NEXT ? 4 : 0);
        if (n < least) least = n, best = t;
    }
    if (best) {
        // What is on its way will fill it. Two there must be, whatever the room, as `is_full` has it.
        const size_t soon = loading_for(best->id);
        if (best->resident.size() + soon >= 2 && best->bytes() + typical_ * (soon + 1) > room(*best)) return;
        return load_next(*best, false);
    }
    if (now_ - swapped_ >= SWAP_NS) {
        swapped_ = now_;
        owed_ = {true, slots_[0] != slots_[1]};
    }
    for (size_t s = 0; s < 2; ++s) {
        if (!std::exchange(owed_[s], false)) continue;
        Theme* t = in_slot(s);
        if (!t || t->spent() || std::none_of(t->resident.begin(), t->resident.end(), [](const Resident& r) { return r.seen; })) continue;
        return load_next(*t, true);
    }
}

// The next file of a theme, from a folder drawn by weight.
void Bank::load_next(Theme& t, bool swap) {
    const auto s = by_lot(t.pictures.size(), rng_, [&](size_t k) { return t.pictures[k].spent() ? 0 : mix_of(t.pictures[k].home); });
    if (!s) return;
    Source& source = t.pictures[*s];
    const Entry* e = source.next(rng_, [&](const Entry& x) {
        for (const Resident& r : t.resident) if (r.file == x.id) return false;
        for (const Load& l : loads_) if (l.file == x.id) return false;
        return !is_bad(x.id, x.rev);
    });
    if (!e) return;
    // Another theme may have it already.
    for (const Theme& o : themes_) {
        for (const Resident& r : o.resident) if (r.file == e->id && r.rev == e->rev && !r.stale) return admit(t, {e->id, e->rev, source.home, r.picture}, swap);
    }
    start_load(t, source.home, *e, swap);
}

void Bank::start_load(const Theme& t, uint32_t home, const Entry& e, bool swap) {
    const uint64_t bytes = std::max(room(t), share() / 4);
    const std::string& path = t.given->pictures[e.at].path;
    out_.tell(0, job::Still{e.id, e.rev, under_root(path), fit(bytes, MOST_PICTURES / 2, FEW)});
    loads_.push_back({e.id, e.rev, t.id, home, path, swap, {}});
}

// Adds a picture that is on the graphics card, and lets the oldest go that has been seen if it was to be replaced.
void Bank::admit(Theme& t, const Resident& r, bool swap) {
    t.resident.push_back(r);
    if (!swap) return;
    if (const size_t k = oldest_seen(t); t.resident[k].seen) unload(t, k);
}

// Picture `id` is complete on the graphics card.
void Bank::land(uint64_t id) {
    for (Reel& r : reels_) if (r.land(id)) return;
    Load* const l = find(loads_, [&](const Load& x) { return x.picture.id == id; });
    if (!l) return;
    const Load load = std::move(*l);
    remove_at(loads_, l);
    typical_ = weight_of(load.picture);
    bool used = false;
    // The file may have been changed again, or taken out of the folder, on the way.
    const auto listed = [&](const Theme& t) -> const Entry* {
        for (const Source& s : t.pictures) if (s.home == load.home) for (const Entry& e : s.entries) if (e.id == load.file) return &e;
        return nullptr;
    };
    // A new version takes the place of the old one wherever that is.
    for (Theme& t : themes_) {
        for (Resident& r : t.resident) {
            if (r.file != load.file) continue;
            const Entry* const e = listed(t);
            if (!used) out_.retire(r.picture, weight_of(r.picture));
            used = true;
            r.picture = load.picture;
            r.rev = load.rev;
            r.stale = e && e->rev != load.rev;
        }
    }
    if (!used && is_on(load.theme)) {
        if (Theme* t = at(load.theme)) {
            if (const Entry* e = listed(*t)) {
                admit(*t, {load.file, load.rev, load.home, load.picture, false, e->rev != load.rev}, load.swap);
                used = true;
            }
        }
    }
    if (!used) out_.retire(load.picture, weight_of(load.picture));
}

void Bank::unfit(Bad bad, bool later) {
    bad.until = later ? now_ + RETRY_NS : 0;
    bad_.push_back(std::move(bad));
    ++note_count_;
}

// Tries files again that could not be read.
void Bank::retry() {
    if (std::erase_if(bad_, [&](const Bad& x) { return x.until != 0 && x.until <= now_; }) == 0) return;
    ++note_count_;
    for (Theme& t : themes_) t.refresh();
    unsettled_ = true;
}

// Finds out that nothing of a theme can be shown, so that it leaves the rotation.
void Bank::weigh(size_t slot) {
    Theme* t = in_slot(slot);
    if (!t || t->barren || (t->pictures.empty() && t->clips.empty()) || !t->resident.empty() || !settled(*t)) return;
    const Reel& r = reels_[reel_of_[slot]];
    if (!t->clips.empty() && (!t->clips_spent || r.tracks[0].state != State::Idle || r.tracks[1].state != State::Idle)) return;
    t->barren = true;
    unsettled_ = true;
}

std::vector<core::Note> Bank::notes() const {
    std::vector<core::Note> all;
    for (const Bad& x : bad_) all.push_back({x.path, 0, 0, x.why});
    all.insert(all.end(), other_notes_.begin(), other_notes_.end());
    return all;
}

// Takes an answer from a decoding thread.
void Bank::deliver(Done answer) {
    const auto load_of = [&](uint32_t file, uint32_t rev) { return find(loads_, [&](const Load& l) { return l.file == file && l.rev == rev && l.picture.id == 0; }); };
    if (const auto* d = std::get_if<done::Still>(&answer)) {
        if (Load* l = load_of(d->file, d->rev)) l->picture = out_.send(0, d->pixels);
        else out_.tell(0, job::Free{d->pixels.at});
    } else if (auto* b = std::get_if<done::Bad>(&answer)) {
        Load* const l = load_of(b->file, b->rev);
        if (!l) return;
        Bad bad{b->file, b->rev, l->home, std::move(l->path), std::move(b->why), 0};
        remove_at(loads_, l);
        unfit(std::move(bad), b->later);
    } else if (const auto* f = std::get_if<done::Frame>(&answer)) {
        reels_[f->track / 2].receive(*f, out_);
    } else if (auto* e = std::get_if<done::End>(&answer)) {
        Reel& r = reels_[e->track / 2];
        const Track& t = r.tracks[e->track % 2];
        if (!e->why.empty() && t.epoch == e->epoch) {
            core::Note note{clip(t.theme, t.file).second, 0, 0, std::move(e->why)};
            if (!find(other_notes_, [&](const core::Note& n) { return n.file == note.file && n.text == note.text; })) {
                if (other_notes_.size() == 32) other_notes_.erase(other_notes_.begin());
                other_notes_.push_back(std::move(note));
                ++note_count_;
            }
        }
        r.ended(e->track, e->epoch, out_);
    } else if (auto* x = std::get_if<done::Broken>(&answer)) {
        Reel& r = reels_[x->track / 2];
        const uint32_t theme = r.tracks[x->track % 2].theme;
        const auto file = r.broke(x->track, x->epoch, out_);
        if (!file) return;
        auto [home, path] = clip(theme, file->first);
        unfit({file->first, file->second, home, std::move(path), std::move(x->why), 0}, x->later);
    }
}

// The folder and the path of a clip.
std::pair<uint32_t, std::string> Bank::clip(uint32_t theme, uint32_t file) const {
    if (const Theme* t = at(theme)) for (const Source& s : t->clips) for (const Entry& e : s.entries) if (e.id == file) return {s.home, t->given->clips[e.at].path};
    return {NONE, {}};
}

// Sees to the clips of a slot: starts what is ready, chooses what follows, asks for frames.
void Bank::turn_reel(size_t slot, uint64_t& spare) {
    const size_t i = reel_of_[slot];
    Theme* t = in_slot(slot);
    if (!t) return;
    Reel& r = reels_[i];
    if (r.install(t->id, false, out_)) t->clips_spent = false;
    const bool seen = watched(i);
    if (r.next().state == State::Idle && !t->clips_spent && !t->clips.empty()) {
        if (seen ? r.wants_next(t->id) : !r.shows(t->id) || r.playing().stale) queue_clip(*t, r);
    }
    if (seen && r.shows(t->id) && quiet(i)) return;
    r.feed(seen, clip_share(slot, *t), spare, out_);
}

// Bytes the clips of the theme in `slot` may have of its share: half, and up to three quarters if they would be late otherwise.
uint64_t Bank::clip_share(size_t slot, const Theme& t) const {
    uint64_t bytes = share();
    if (!t.pictures.empty()) return std::clamp(reels_[reel_of_[slot]].wants(), bytes / 2, bytes / 4 * 3);
    // If the next theme has only clips too, it needs no more than the start of one.
    if (const Theme* n = in_slot(NEXT); slot != NEXT && n && n->pictures.empty()) {
        uint64_t taken = reels_[reel_of_[NEXT]].needs();
        for (size_t r = 0; r < REELS; ++r) if (!in_slots(r)) taken += reels_[r].needs();
        bytes += (bytes - std::min(bytes, taken)) / 2;
    }
    return bytes;
}

// Nothing has asked for a frame of it in a while.
bool Bank::quiet(size_t r) const {
    return std::none_of(sides_.begin(), sides_.end(), [&](const Side& s) { return s.movie == r && s.idle <= FORGOTTEN; });
}

void Bank::queue_clip(Theme& t, Reel& r) {
    const Track& playing = r.playing();
    // The one that plays goes round by itself. A changed one is opened anew.
    const uint32_t same = playing.state != State::Idle && playing.theme == t.id && !playing.stale && playing.pixels <= frame_limit_ ? playing.file : 0;
    std::vector<uint64_t> weights;
    for (const Source& s : t.clips) weights.push_back(mix_of(s.home));
    while (const auto s = by_lot(weights.size(), rng_, [&](size_t k) { return weights[k]; })) {
        Source& source = t.clips[*s];
        const Entry* e = source.deal(rng_, [&](const Entry& x) { return x.id != same && !is_bad(x.id, x.rev); });
        if (!e) {
            weights[*s] = 0;
            continue;
        }
        source.recent.add(e->id);
        // As large as the screen and no larger, though a pattern may show it closer: every frame has to be sent.
        Fit f = fit(share(), 12, 6);
        f.grow = 1;
        f.pixels = frame_limit_;
        return r.queue(t.id, e->id, e->rev, under_root(t.given->clips[e->at].path), f, out_);
    }
    t.clips_spent = true;
}

void Bank::update(uint64_t elapsed_ns) {
    now_ += elapsed_ns;
    if (!out_.landed.empty()) {
        landing_.swap(out_.landed);
        for (const uint64_t id : landing_) land(id);
        landing_.clear();
    }
    if (!incoming_.empty()) take_in();
    if (tight_ && !out_.leaving()) make_room();
    tight_ = false;
    if (film_ && is_busy()) return;
    retry();
    settle();
    feed();
    for (size_t s = 0; s < 3; ++s) weigh(s);
    // Clips may have come to need more than when these were loaded.
    for (size_t s = 0; s < 3; ++s) {
        Theme* t = in_slot(s);
        if (t && t->resident.size() > 2 && t->bytes() > room(*t) + typical_) unload(*t, oldest_seen(*t));
    }
    load();
}

// Something is being read, decoded, sent or deleted.
bool Bank::is_busy() const {
    if (!loads_.empty() || !out_.uploads.empty() || !out_.landed.empty() || out_.leaving()) return true;
    return std::any_of(reels_.begin(), reels_.end(), [](const Reel& r) { return r.tracks[0].asked + r.tracks[1].asked > 0; });
}

uint64_t Bank::coming() const {
    uint64_t sum = 0;
    for (const Reel& r : reels_) sum += r.coming();
    return sum;
}

// Has the clips decoded further.
void Bank::feed() {
    // What may still be put in main memory, less what is on its way there.
    const uint64_t taken = out_.waiting + coming();
    uint64_t spare = memory_.main - std::min<uint64_t>(memory_.main, taken);
    for (size_t s = 0; s < 3; ++s) turn_reel(s, spare);
    // Movies of themes that have left play on until their side cuts.
    for (size_t r = 0; r < REELS; ++r) if (watched(r) && !in_slots(r)) reels_[r].feed(true, share() / 2, spare, out_);
}

// One tick of content time. Not called while paused.
void Bank::tick() {
    bool moved = false;
    for (size_t r = 0; r < REELS; ++r) if (watched(r) && !quiet(r)) moved |= reels_[r].advance(tick_, out_);
    for (Reel& r : reels_) ease(r);
    for (size_t s = 0; s < 2; ++s) {
        Side& side = sides_[s];
        side.idle += tick_;
        if (side.movie == reel_of_[s] || side.movie == NOWHERE || side.idle <= GONE) continue;
        side.movie = NOWHERE;
        clear_reels();
    }
    // The frame that follows is asked for at once, not at the next `update`.
    if (moved) feed();
}

// Drawing

// A picture of this side's theme that has not been shown lately, or the empty one.
Picture Bank::still(bool second) {
    const Theme* t = in_slot(second);
    if (!t || t->resident.empty()) return {};
    // The folder first, by weight, then a picture of it.
    const auto s = by_lot(t->pictures.size(), rng_, [&](size_t k) -> uint64_t {
        const uint32_t home = t->pictures[k].home;
        return std::any_of(t->resident.begin(), t->resident.end(), [&](const Resident& r) { return r.home == home; }) ? mix_of(home) : 0;
    });
    if (!s) return {};
    const uint32_t home = t->pictures[*s].home;
    const Recent& recent = t->pictures[*s].recent;
    const auto count = static_cast<size_t>(std::count_if(t->resident.begin(), t->resident.end(), [&](const Resident& r) { return r.home == home; }));
    const auto good = [&](const Resident& r) { return r.home == home && !recent.holds(r.file, apart(count)); };
    const auto choice = static_cast<uint64_t>(std::count_if(t->resident.begin(), t->resident.end(), good));
    if (choice == 0) return {};
    uint64_t left = rng_.below(choice);
    for (const Resident& r : t->resident) {
        if (!good(r) || left-- > 0) continue;
        const Picture p = r.picture;
        mark_shown(r.file);
        return p;
    }
    return {};
}

// Remembers it in every theme that has the picture, so that the sides do not repeat each other.
void Bank::mark_shown(uint32_t file) {
    for (size_t s = 0; s < 3; ++s) {
        if ((s > 0 && slots_[s] == slots_[0]) || (s > 1 && slots_[s] == slots_[1])) continue;
        Theme* t = in_slot(s);
        if (!t) continue;
        for (Resident& r : t->resident) {
            if (r.file != file) continue;
            r.seen = true;
            for (Source& x : t->pictures) if (x.home == r.home) x.recent.add(file);
        }
    }
}

// The frame its movie is at, or the empty picture.
Picture Bank::film_frame(size_t side) {
    sides_[side].idle = 0;
    return sides_[side].movie == NOWHERE ? Picture{} : reels_[sides_[side].movie].frame();
}

// A new picture for a cut: one of the side's theme if it has any, else its movie. The empty one if nothing is ready; then what is on screen should
// stay. At the very start a side takes one of the other's rather than leave the screen black.
Picture Bank::image(bool second) {
    Side& side = sides_[second];
    Picture p = still(second);
    if (p.id == 0 && reels_[reel_of_[second]].shows(slots_[second])) {
        // A cut asks for something new, so a theme of clips moves on to the next one.
        change_film(second);
        p = film_frame(second);
    }
    if (p.id != 0) side.begun = true;
    else if (!side.begun) return still(!second);
    return p;
}

// A cut in the side's movie. It goes over to the theme that is on that side now, and to the next clip if this one has come to its end. A clip that is
// not ready yet comes in at a later cut. If the theme has nothing at all, what there is stays.
void Bank::change_film(bool second) {
    Side& side = sides_[second];
    const size_t r = reel_of_[second];
    const uint32_t theme = slots_[second];
    side.idle = 0;
    if (side.movie != r) {
        const bool shows = reels_[r].shows(theme);
        const Theme* t = in_slot(second);
        if (!shows && (!t || t->resident.empty())) return;
        side.movie = shows ? r : NOWHERE;
        return clear_reels();
    }
    // The other side may still show the same reel, from before the themes changed, and has not cut.
    if (sides_[!second].movie == r && reel_of_[!second] != r) return;
    if (reels_[r].install(theme, true, out_)) if (Theme* t = at(theme)) t->clips_spent = false;
}

Picture Bank::frame(Picture picture, bool second, bool moves) {
    if (!moves && !is_frame(picture)) return picture;
    const Picture now = film_frame(second);
    return now.id != 0 ? now : picture;
}

void Bank::phrase(bool second, core::Use use, std::string& out) {
    if (say_.empty()) return theme_phrase(second, use != core::Use::Rows, out);
    // The show has words of its own: those, whole and in order from the first.
    if (use == core::Use::Title) said_ = said_ ? (*said_ + 1) % say_.size() : 0;
    out += say_[said_.value_or(0)];
}

// Adds a phrase of this side's theme. The folder comes first, by weight, then a phrase of it. Those for the rows may repeat, or one screen of them
// would use up every phrase; the others keep their distance from one another.
void Bank::theme_phrase(size_t s, bool spaced, std::string& out) {
    Theme* t = in_slot(s);
    if (!t) return;
    const auto& words = t->given->words;
    const auto k = by_lot(words.size(), lots_, [&](size_t i) { return words[i].lines.empty() ? 0 : mix_of(words[i].home); });
    if (!k) return;
    const std::vector<std::string>& lines = words[*k].lines;
    if (!spaced) {
        out += lines[lots_.below(lines.size())];
        return;
    }
    // Both sides may have inherited the same phrases.
    Recent other;
    if (slots_[1 - s] != slots_[s]) if (const Theme* o = in_slot(1 - s)) for (const Said& w : o->said) if (w.home == words[*k].home) other = w.recent;
    out += lines[t->said[*k].next(lines, other, lots_)];
}

void Bank::font(std::string& out) {
    const Theme* t = in_slot(0);
    if (!t) return;
    const auto& fonts = t->given->fonts;
    if (fonts.empty()) {
        out += system_font_;
        return;
    }
    const std::string& path = fonts[lots_.below(fonts.size())].path;
    out += root_;
    if (!root_.empty() && root_.back() != '/') out += '/';
    out += path;
}

std::vector<std::string> Bank::names() const {
    std::vector<std::string> all;
    for (size_t s = 0; s < 3; ++s) if (const Theme* t = in_slot(s)) all.push_back(t->given->name);
    return all;
}

bool Bank::blank() const {
    for (size_t s = 0; s < 3; ++s) if (const Theme* t = in_slot(s); t && !t->resident.empty()) return false;
    for (const Reel& r : reels_) if (!r.playing().shots.empty()) return false;
    return slots_[0] == NONE || usable() == 0;
}

// The graphics card

void Bank::excess(std::vector<uint64_t>& out) const {
    if (out_.retired.empty() || out_.on_card + typical_ <= limit()) return;
    for (const auto& r : out_.retired) out.push_back(r.id);
}

std::optional<core::Piece> Bank::piece(size_t most) {
    const Upload* best = nullptr;
    uint32_t least = UINT32_MAX;
    const uint64_t full = limit();
    for (const Upload& u : out_.uploads) {
        if (!u.open()) continue;
        const uint32_t rank = urgency(u);
        if (u.cut == 0 && rank >= PATIENT && out_.on_card + u.pixels.bytes() > full && can_make_room()) {
            tight_ = true;
            continue;
        }
        if (rank < least) least = rank, best = &u;
        // The first is the oldest. Films can take all that can be sent, and what is to follow them would never come.
        if (pieces_ % 8 == 7) break;
    }
    if (!best) return std::nullopt;
    ++pieces_;
    return std::optional<core::Piece>(std::in_place, *this, out_.cut(static_cast<size_t>(best - out_.uploads.data()), most));
}

// Something can go to make room for a new picture, or is going.
bool Bank::can_make_room() const {
    if (out_.leaving()) return true;
    for (size_t s = 0; s < 3; ++s) if (const Theme* t = in_slot(s); t && t->resident.size() > 2) return true;
    return false;
}

// Lets a picture go from the theme with the most.
void Bank::make_room() {
    Theme* best = nullptr;
    size_t most = 2;
    for (size_t s = 0; s < 3; ++s) if (Theme* t = in_slot(s); t && t->resident.size() > most) most = t->resident.size(), best = t;
    if (best) unload(*best, oldest_seen(*best));
}

// How soon a picture is needed; less is sooner. One that has been begun is finished before others like it.
uint32_t Bank::urgency(const Upload& u) const {
    const uint32_t begun = u.cut > 0 ? 0 : 1;
    if (u.thread == 0) {
        const auto l = std::find_if(loads_.begin(), loads_.end(), [&](const Load& x) { return x.picture.id == u.picture.id; });
        if (l == loads_.end()) return 90 + begun;
        if (l->theme != slots_[0] && l->theme != slots_[1]) return 60 + begun;
        // A side with nothing to show at all.
        const Theme* t = at(l->theme);
        return t && t->resident.empty() ? begun : 40 + begun;
    }
    const size_t r = u.thread - 1;
    const Track& t = reels_[r].playing();
    if (!watched(r)) return 70 + begun;
    if (std::none_of(t.shots.begin(), t.shots.end(), [&](const Shot& s) { return s.picture.id == u.picture.id; })) return (t.shots.empty() ? 2 : 50) + begun;
    // The fewer frames it has left, the sooner.
    uint32_t left = 0;
    for (size_t k = t.at; k < t.shots.size(); ++k) left += t.shots[k].on;
    return left < 3 ? left * 10 + begun + 1 : 30 + begun;
}

bool Bank::hungry() const {
    if (more_ || !incoming_.empty() || (film_ && is_busy())) return true;
    if (slots_[0] == NONE) return false;
    // Whenever the themes are to change, the next must be there.
    if (usable() > 1 && (repeats() || !next_is_ready())) return true;
    for (const Side& s : sides_) if (s.movie != NOWHERE && s.idle <= FORGOTTEN && reels_[s.movie].dry()) return true;
    for (size_t s = 0; s < 2; ++s) {
        const Theme* t = in_slot(s);
        if (!t) continue;
        const Reel& r = reels_[reel_of_[s]];
        if (r.shows(slots_[s])) continue;
        const bool opening = r.tracks[0].state != State::Idle || r.tracks[1].state != State::Idle;
        if (!t->clips.empty() && (opening || !t->clips_spent)) return true;
        if (t->resident.empty() && !settled(*t)) return true;
    }
    return false;
}

Figures Bank::figures() const {
    Figures f{out_.on_card, out_.waiting};
    for (size_t s = 0; s < 3; ++s) {
        if (const Theme* t = in_slot(s)) f.pictures[s] = t->resident.size();
        const Reel& r = reels_[reel_of_[s]];
        f.frames[s] = r.tracks[0].shots.size() + r.tracks[1].shots.size();
    }
    for (const Reel& r : reels_) f.late += r.late;
    return f;
}

}  // namespace themes
