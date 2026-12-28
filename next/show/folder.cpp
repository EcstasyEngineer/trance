#include "show/folder.h"

#include <algorithm>

#include "json/json.h"

namespace show {

using core::catalog::File;
using core::catalog::Pattern;
using core::catalog::Phrases;
using core::catalog::Theme;
using core::catalog::Update;
using std::string;
using std::string_view;

namespace {

constexpr std::uint64_t MS = 1'000'000;
// One turn of looking through folders.
constexpr std::uint64_t TURN = 5 * MS;
// A folder is listed again once it has been quiet this long, so that a save in several steps is seen as one,
constexpr std::uint64_t QUIET = 60 * MS;
// or after this long if it never is.
constexpr std::uint64_t PATIENCE = 500 * MS;
// How often to try again with a file that somebody is still writing, or that could not be read.
constexpr std::uint64_t RETRY = 250 * MS;
// How often to see that the folder is still there, or to look through it all where changes are not reported.
constexpr std::uint64_t BEAT = 2000 * MS;
constexpr std::uint32_t ROOT = 0;
constexpr string_view PATTERN = ".pattern";

string under(string_view folder, string_view name) {
    string s(folder);
    if (!s.ends_with('/')) s += '/';
    return s += name;
}

// The folder that a path is in: what is before its last slash.
string_view parent(string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == path.npos ? string_view() : path.substr(0, slash);
}

// What the settings say about `name`. A capital or a backslash more or less is not a different folder on Windows.
template <class T>
const T* setting(const core::Named<T>& all, string_view name) {
    const T* near = nullptr;
    for (const auto& [there, value] : all) {
        if (there == name) return &value;
        if (!near && same_name(there, name)) near = &value;
    }
    return near;
}

template <class T>
bool any_only(const core::Named<T>& all) {
    return std::any_of(all.begin(), all.end(), [](const auto& x) { return x.second.only; });
}

// One that alone is to play plays, whatever weight it had among the others.
template <class T>
std::uint32_t weight_of(const T& s, bool others) {
    if (!s.on || (others && !s.only)) return 0;
    return s.only ? std::max(s.weight, 1u) : s.weight;
}

string name_of(const string& folder) { return folder.empty() ? "/" : folder; }

core::Note plain(string text) { return {.text = std::move(text)}; }

}  // namespace

std::unique_ptr<Folder> Folder::open(string_view path, Options options, string& why) {
    std::unique_ptr<Folder> made(new Folder(std::move(options)));
    Folder& f = *made;
    f.root_ = path;
    std::replace(f.root_.begin(), f.root_.end(), '\\', '/');
    if (extension(f.root_) == "json") {
        const std::size_t slash = f.root_.rfind('/');
        f.file_ = f.root_.substr(slash + 1);
        f.root_ = slash == string::npos ? "." : slash == 0 ? "/" : f.root_.substr(0, slash);
        // `C:` alone would be wherever that drive was last.
        if (f.root_.size() == 2 && f.root_[1] == ':') f.root_ += '/';
    }
    while (f.root_.size() > 1 && f.root_.ends_with('/') && !f.root_.ends_with(":/")) f.root_.pop_back();
    f.last_file_ = static_cast<std::uint32_t>(f.options_.builtin.size());
    f.changes_ = json::object();
    f.dirs_.push_back({.here = true, .dirty = true});
    // Listening starts first, so nothing that changes during the first look is missed.
    f.watch_ = f.options_.disk->watch(f.root_);
    const std::uint64_t now = f.options_.clock();
    f.beat_ = now + BEAT;
    f.look({ROOT, false}, now);
    if (f.missing_) {
        why = f.root_ + " cannot be opened: " + f.dirs_[ROOT].fault;
        return nullptr;
    }
    f.news_ = true;
    return made;
}

string Folder::path_of(string_view name) const { return name.empty() ? root_ : under(root_, name); }

std::optional<std::uint32_t> Folder::id_of(string_view name) const {
    if (name.empty()) return ROOT;
    const auto at = ids_.find(string(name));
    if (at == ids_.end()) return {};
    return at->second;
}

std::optional<Update> Folder::poll() {
    const std::uint64_t now = options_.clock();
    listen(now);
    while (next_ < queue_.size()) {
        const Job job = std::move(queue_[next_++]);
        look(job, now);
        // The first thing that can be shown is worth telling at once.
        if (!started_ && !dirs_[job.dir].entries.empty()) break;
        if (options_.clock() - now > TURN) break;
    }
    if (next_ == queue_.size()) {
        queue_.clear();
        next_ = 0;
        if (opening_ && !missing_) {
            opening_ = false;
            ahead_.reset();
            news_ = true;
        }
    }
    // Whoever was told that there is more waits to hear that this was all.
    if (!news_ && !(told_more_ && !more())) return {};
    news_ = false;
    return settle();
}

std::uint64_t Folder::due() const {
    if (more() || news_) return 0;
    std::uint64_t when = beat_;
    for (const std::uint32_t id : touched_) when = std::min(when, std::min(dirs_[id].last + QUIET, dirs_[id].first + PATIENCE));
    return when;
}

void Folder::listen(std::uint64_t now) {
    bool beat = now >= beat_;
    if (beat) beat_ = now + BEAT;
    if (watch_) {
        std::vector<Touched> all;
        const Watch::Heard heard = watch_->hear(all);
        if (heard == Watch::Heard::TooMuch) touch(ROOT, true, now);
        if (heard == Watch::Heard::Lost || (beat && (watch_->moved_away() || !options_.disk->there(root_)))) {
            watch_.reset();
            // Look for it straight away.
            beat = true;
        }
        for (const Touched& t : all) {
            // A folder is "edited" whenever something in it is, and that has an event of its own.
            if (t.edited && ids_.contains(t.path)) continue;
            if (const auto id = id_of(parent(t.path)); id && dirs_[*id].here) touch(*id, false, now);
        }
    }
    if (beat && !watch_) {
        watch_ = options_.disk->watch(root_);
        queue_.push_back({ROOT, true});
    }
    std::erase_if(touched_, [&](std::uint32_t id) {
        Dir& d = dirs_[id];
        if (now < d.last + QUIET && now < d.first + PATIENCE) return false;
        queue_.push_back({id, d.deep});
        d.last = 0;
        d.deep = false;
        return true;
    });
}

// Has the folder listed again soon.
void Folder::touch(std::uint32_t id, bool deep, std::uint64_t when) {
    Dir& d = dirs_[id];
    if (!d.last) {
        d.first = when;
        touched_.push_back(id);
    }
    d.last = when + 1;
    d.deep |= deep;
}

// Lists one folder and works out what is different.
void Folder::look(const Job& job, std::uint64_t now) {
    if (!dirs_[job.dir].here || (missing_ && job.dir != ROOT)) return;
    const string name = dirs_[job.dir].name;
    const string place = path_of(name);
    Listing own;
    Listing& listing = job.ahead ? *job.ahead : own;
    if (!job.ahead) own.place = place;
    listing.need(*options_.disk);
    std::vector<Found>& found = listing.found;
    if (const Error why = listing.error) {
        // If the whole show has just gone, this folder is not deleted, and neither is what was loaded from it.
        const bool gone = job.dir != ROOT && !options_.disk->there(root_);
        unlisted(gone ? ROOT : job.dir, why, now);
        return;
    }
    if (job.dir == ROOT && missing_) {
        missing_ = false;
        news_ = true;
    }
    ++pass_;
    std::vector<Entry> old = std::move(dirs_[job.dir].entries);
    std::size_t next_old = 0;
    std::vector<Entry> entries;
    entries.reserve(found.size());
    std::vector<string> links, strange;
    std::optional<Stamp> settings;
    // When to look again although nothing may tell us to, or 0.
    std::uint64_t again = 0;
    bool same = true;
    for (Found& e : found) {
        if (e.what == What::Folder) {
            enter(job, name.empty() ? std::move(e.name) : under(name, e.name));
            continue;
        }
        if (e.what == What::Link) {
            links.push_back(std::move(e.name));
            continue;
        }
        if (job.dir == ROOT && same_name(e.name, file_)) {
            settings = Stamp{e.size, e.time};
            continue;
        }
        const Kind kind = kind_of(e.name);
        if (kind == Kind::Junk) continue;
        if (kind == Kind::Unreadable) {
            strange.push_back(extension(e.name));
            continue;
        }
        while (next_old < old.size() && old[next_old].name < e.name) {
            ++next_old;
            same = false;
        }
        const bool known = next_old < old.size() && old[next_old].name == e.name;
        Entry x;
        if (known) x = std::move(old[next_old++]);
        if (known && x.size == e.size && x.time == e.time) {
            entries.push_back(std::move(x));
            continue;
        }
        // Half a file is worse than the old one, or none. During the first look there is no old one to keep and there are thousands to
        // ask about, and a file still being written then is seen to change when it is done.
        if (!opening_ && !options_.disk->finished(under(place, e.name))) {
            again = RETRY;
            if (known) entries.push_back(std::move(x));
            continue;
        }
        same = false;
        x.size = e.size;
        x.time = e.time;
        if (known) {
            ++x.rev;
        } else {
            x.id = ++last_file_;
            x.kind = kind;
            x.name = std::move(e.name);
        }
        if (kind == Kind::Words || kind == Kind::Pattern) {
            if (!x.text) x.text = std::make_unique<Entry::Text>();
            if (!keep_text(*x.text, kind == Kind::Words, under(place, x.name))) {
                // Different from any real time, so the next look reads it again.
                x.time = 0;
                if (!again) again = BEAT;
            }
        }
        entries.push_back(std::move(x));
    }
    same &= next_old == old.size();
    for (std::uint32_t c = 1; c < dirs_.size(); ++c) {
        if (dirs_[c].here && dirs_[c].up == job.dir && dirs_[c].seen != pass_) leave(c);
    }
    Dir& d = dirs_[job.dir];
    if (!same || links != d.links || strange != d.strange || !d.fault.empty()) {
        d.dirty = true;
        news_ = true;
    }
    d.entries = std::move(entries);
    d.patterns = std::any_of(d.entries.begin(), d.entries.end(), [](const Entry& e) { return e.kind == Kind::Pattern; });
    d.links = std::move(links);
    d.strange = std::move(strange);
    d.fault.clear();
    if (job.dir == ROOT && !read_settings(settings)) again = RETRY;
    if (again) touch(job.dir, false, now + again);
}

// The folder `name` is in this one.
void Folder::enter(const Job& parent_job, string name) {
    const auto [at, fresh] = ids_.try_emplace(name, static_cast<std::uint32_t>(dirs_.size()));
    const std::uint32_t id = at->second;
    if (fresh) dirs_.push_back({.name = name, .up = parent_job.dir});
    Dir& d = dirs_[id];
    d.seen = pass_;
    if (d.here && !parent_job.deep) return;
    d.here = true;
    if (opening_ && options_.helpers && !ahead_) ahead_ = std::make_unique<Ahead>(*options_.disk, options_.helpers);
    queue_.push_back({id, parent_job.deep, ahead_ ? ahead_->begin(path_of(name)) : nullptr});
    // If only some themes play, they are looked for first.
    if (!opening_) return;
    for (const auto& [theme, s] : show_.themes) {
        if (s.only && theme.size() >= name.size() && same_name(string_view(theme).substr(0, name.size()), name)) {
            std::swap(queue_[next_], queue_.back());
            return;
        }
    }
}

// The folder has gone, and everything in it.
void Folder::leave(std::uint32_t id) {
    Dir& d = dirs_[id];
    d.entries.clear();
    d.links.clear();
    d.strange.clear();
    d.fault.clear();
    d.here = false;
    d.dirty = true;
    news_ = true;
    for (std::uint32_t c = 1; c < dirs_.size(); ++c) {
        if (dirs_[c].here && dirs_[c].up == id) leave(c);
    }
}

void Folder::unlisted(std::uint32_t id, Error error, std::uint64_t now) {
    Dir& d = dirs_[id];
    if (id == ROOT) {
        news_ |= !missing_;
        missing_ = true;
        d.fault = in_words(error);
        return;
    }
    if (not_there(error)) {
        leave(id);
        return;
    }
    string why = d.name + " cannot be opened: " + in_words(error);
    if (d.fault != why) {
        d.fault = std::move(why);
        news_ = true;
    }
    touch(id, false, now + BEAT);
}

// Fills in the phrases of a text file or the source of a pattern. False when it could not be read this time.
bool Folder::keep_text(Entry::Text& x, bool words, const string& path) {
    string bytes;
    if (const Error e = options_.disk->read(path, LONGEST_TEXT, bytes)) {
        x.fault = {0, 0, e == TOO_LONG ? "is over 1 MB" : "cannot be read: " + in_words(e)};
        // Too long will still be too long in a moment; anything else may pass.
        return e == TOO_LONG;
    }
    string text = text_of(bytes).value_or("");
    x.fault = {};
    if (words) {
        std::size_t cut = 0;
        x.lines = phrases(text, cut);
        if (cut) {
            x.fault.why = "has " + (cut == 1 ? "a line" : std::to_string(cut) + " lines") + " of more than " + std::to_string(LONGEST_PHRASE) + " letters, which " +
                          (cut == 1 ? "ends" : "end") + " there. Every line is a phrase of its own.";
        }
    } else if (auto bad = options_.check(text)) {
        x.fault = std::move(*bad);
    } else {
        x.lines.assign(1, std::move(text));
    }
    return true;
}

// Works out themes, patterns and notes again where something could have changed them, and reports the differences.
std::optional<Update> Folder::settle() {
    Update u;
    if (restyled_ || std::any_of(dirs_.begin(), dirs_.end(), [](const Dir& d) { return d.dirty; })) {
        settle_themes(u);
        settle_patterns(u);
    }
    restyled_ = false;
    if (reset_show_) u.show = std::make_shared<const core::Show>(show_);
    reset_show_ = false;
    u.more = more();
    std::vector<core::Note> notes = all_notes();
    if (notes != notes_) {
        notes_ = std::move(notes);
        u.notes = notes_;
    }
    if (u.themes.empty() && u.patterns.empty() && u.gone.empty() && u.gone_patterns.empty() && !u.show && !u.notes && (u.more || !told_more_)) return {};
    told_more_ = u.more;
    return u;
}

void Folder::settle_themes(Update& u) {
    const bool only = any_only(show_.themes);
    themes_.resize(dirs_.size());
    for (std::uint32_t i = 0; i < dirs_.size(); ++i) {
        if (!dirs_[i].dirty && !restyled_) {
            const core::Theme* s = setting(show_.themes, name_of(dirs_[i].name));
            if (!s || !s->inherit) continue;
        }
        auto t = theme_of(i, only);
        if (!t) {
            if (themes_[i]) u.gone.push_back(i);
            themes_[i] = nullptr;
            continue;
        }
        if (t->weight && !(t->pictures.empty() && t->clips.empty())) started_ = true;
        if (themes_[i] && *themes_[i] == *t) continue;
        themes_[i] = std::make_shared<const Theme>(std::move(*t));
        u.themes.push_back(themes_[i]);
    }
    for (Dir& d : dirs_) d.dirty = false;
}

std::optional<Theme> Folder::theme_of(std::uint32_t id, bool only) const {
    const auto has_media = [&](const Dir& d) { return d.here && std::any_of(d.entries.begin(), d.entries.end(), [](const Entry& e) { return e.kind != Kind::Pattern; }); };
    if (!has_media(dirs_[id])) return {};
    static const core::Theme usual;
    const auto said_of = [&](std::uint32_t i) -> const core::Theme& {
        const core::Theme* s = setting(show_.themes, name_of(dirs_[i].name));
        return s ? *s : usual;
    };
    const core::Theme& own = said_of(id);
    Theme t{.id = id, .name = name_of(dirs_[id].name), .weight = weight_of(own, only)};
    gather(id, own, nullptr, t);
    std::uint32_t at = id;
    for (bool inherit = own.inherit; inherit && at != ROOT;) {
        at = dirs_[at].up;
        // A folder that only holds folders has nothing to pass on; look past it.
        if (!has_media(dirs_[at])) continue;
        const core::Theme& from = said_of(at);
        gather(at, own, &from, t);
        inherit = from.inherit;
    }
    return t;
}

// Adds what a folder holds itself, except what the theme or that folder leaves out.
void Folder::gather(std::uint32_t id, const core::Theme& own, const core::Theme* from, Theme& t) const {
    const Dir& d = dirs_[id];
    t.pictures.reserve(t.pictures.size() + d.entries.size());
    const string prefix = d.name + "/";
    bool words = false;
    for (const Entry& e : d.entries) {
        if (e.kind == Kind::Pattern || skipped(e.name, own.skip) || (from && skipped(e.name, from->skip))) continue;
        if (e.kind == Kind::Words) {
            if (!words) t.words.push_back({.home = id});
            words = true;
            auto& lines = t.words.back().lines;
            lines.insert(lines.end(), e.text->lines.begin(), e.text->lines.end());
            continue;
        }
        auto& all = e.kind == Kind::Picture ? t.pictures : e.kind == Kind::Clip ? t.clips : t.fonts;
        all.push_back({e.id, e.rev, id, id == ROOT ? e.name : prefix + e.name});
    }
}

void Folder::settle_patterns(Update& u) {
    struct Named {
        std::uint32_t id;
        string name;
        string_view source;
    };
    std::vector<Named> now;
    for (const Dir& d : dirs_) {
        if (!d.here || !d.patterns) continue;
        for (const Entry& e : d.entries) {
            if (e.kind != Kind::Pattern || e.text->lines.empty()) continue;
            const string_view stem = string_view(e.name).substr(0, e.name.size() - PATTERN.size());
            now.push_back({e.id, d.name.empty() ? string(stem) : under(d.name, stem), e.text->lines[0]});
        }
    }
    std::uint32_t id = 0;
    for (const Builtin& b : options_.builtin) {
        ++id;
        if (std::none_of(now.begin(), now.end(), [&](const Named& n) { return same_name(n.name, b.name); })) now.push_back({id, string(b.name), b.source});
    }
    std::sort(now.begin(), now.end(), [](const Named& a, const Named& b) { return a.id < b.id; });
    const bool only = any_only(show_.patterns);
    const core::PatternChoice usual;
    std::vector<std::shared_ptr<const Pattern>> next;
    auto old = patterns_.begin();
    for (Named& n : now) {
        for (; old != patterns_.end() && (*old)->id < n.id; ++old) u.gone_patterns.push_back((*old)->id);
        const bool known = old != patterns_.end() && (*old)->id == n.id;
        const core::PatternChoice* s = setting(show_.patterns, n.name);
        const std::uint32_t weight = weight_of(s ? *s : usual, only);
        const bool same = known && (*old)->source == n.source;
        if (same && (*old)->weight == weight && (*old)->name == n.name) {
            next.push_back(*old++);
            continue;
        }
        const std::uint32_t rev = known ? (*old)->rev + !same : 1;
        next.push_back(std::make_shared<const Pattern>(Pattern{n.id, rev, std::move(n.name), weight, string(n.source)}));
        u.patterns.push_back(next.back());
        if (known) ++old;
    }
    for (; old != patterns_.end(); ++old) u.gone_patterns.push_back((*old)->id);
    patterns_ = std::move(next);
}

// Everything the owner should know, the most serious first.
std::vector<core::Note> Folder::all_notes() const {
    std::vector<core::Note> notes;
    if (missing_) notes.push_back(plain(root_ + " is not there now. What was loaded keeps playing until it is back."));
    const auto blamed = [&](const string& name, const Fault& fault, const char* more) {
        if (fault.line) {
            notes.push_back({name, fault.line, fault.col, fault.why + more});
        } else {
            notes.push_back(plain(name + " " + fault.why + more));
        }
    };
    if (!fault_.why.empty()) blamed(file_, fault_, "");
    if (!clashes_.empty() && fault_.why.empty()) {
        string names;
        for (const string& c : clashes_) names += (names.empty() ? "" : ", ") + c;
        notes.push_back(plain(file_ + " was also changed outside trance. Saving replaces what was written there for " + names));
    }
    std::vector<std::pair<string, std::size_t>> endings;
    std::size_t sounds = 0;
    std::vector<string> quiet;
    for (const Dir& d : dirs_) {
        if (!d.here) continue;
        if (!d.fault.empty() && !d.name.empty()) notes.push_back(plain(d.fault));
        const string folder = d.name.empty() ? "" : d.name + "/";
        for (const Entry& e : d.entries) {
            if (e.text && !e.text->fault.why.empty()) blamed(folder + e.name, e.text->fault, e.kind == Kind::Pattern && !e.text->lines.empty() ? " (the last good version still plays)" : "");
        }
        for (const string& l : d.links) notes.push_back(plain(folder + l + " is a link to another folder. Links are not followed."));
        for (const string& s : d.strange) {
            if (is_sound(s)) {
                ++sounds;
                if (quiet.empty() || quiet.back() != d.name) quiet.push_back(d.name);
                continue;
            }
            const auto at = std::find_if(endings.begin(), endings.end(), [&](const auto& x) { return x.first == s; });
            if (at == endings.end()) {
                endings.emplace_back(s, 1);
            } else {
                ++at->second;
            }
        }
    }
    if (sounds) {
        const string place = quiet.size() > 1 ? std::to_string(quiet.size()) + " folders" : quiet[0].empty() ? "the show's own folder" : quiet[0];
        notes.push_back(plain("trance plays no sound files; " + std::to_string(sounds) + " left out in " + place + "."));
    }
    for (const auto& [ending, n] : endings) {
        notes.push_back(plain(std::to_string(n) + " ." + ending + (n == 1 ? " file is" : " files are") + " left out: trance cannot read that kind."));
    }
    if (opening_ || missing_) return notes;
    const auto nobody = [&](const auto& all, const char* what, const string& name) {
        if (std::any_of(all.begin(), all.end(), [&](const auto& x) { return x && same_name(name, x->name); })) return;
        notes.push_back(plain(file_ + ": there is no " + what + " \"" + name + "\"."));
    };
    for (const auto& t : show_.themes) nobody(themes_, "theme", t.first);
    for (const auto& p : show_.patterns) nobody(patterns_, "pattern", p.first);
    if (std::none_of(themes_.begin(), themes_.end(), [](const auto& t) { return t && t->weight && !(t->pictures.empty() && t->clips.empty()); })) {
        notes.push_back(plain("There is nothing to show: no theme that is on has a picture or a clip."));
    }
    return notes;
}

}  // namespace show
