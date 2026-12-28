// The settings file and the changes laid over it.
#include <algorithm>
#include <charconv>

#include "json/json.h"
#include "show/folder.h"

namespace show {

using core::Json;
using std::string;
using std::string_view;

namespace {

// A `null` only says that the file's value counts, so changes of nothing else change nothing.
bool says_something(const Json& v) {
    if (v.kind != Json::Kind::Object) return v.kind != Json::Kind::Null;
    return std::any_of(v.members.begin(), v.members.end(), [](const auto& m) { return says_something(m.second); });
}

Json value_of(string_view text) {
    core::Misread why;
    return core::read_json(text, why).value_or(json::object());
}

// Whether both say the same. `70` and `70.0` do.
bool alike(const Json& a, const Json& b) {
    if (a.kind != b.kind || a.items.size() != b.items.size() || a.members.size() != b.members.size()) return false;
    if (a.kind == Json::Kind::Number) {
        float x = 0, y = 1;
        std::from_chars(a.text.data(), a.text.data() + a.text.size(), x);
        std::from_chars(b.text.data(), b.text.data() + b.text.size(), y);
        return a.text == b.text || x == y;
    }
    for (std::size_t i = 0; i < a.items.size(); ++i) {
        if (!alike(a.items[i], b.items[i])) return false;
    }
    for (std::size_t i = 0; i < a.members.size(); ++i) {
        if (a.members[i].first != b.members[i].first || !alike(a.members[i].second, b.members[i].second)) return false;
    }
    return a.text == b.text;
}

// The settings in `layer` whose value in the file went from `was` to `is`, and is not what the layer wants anyway. One in `known` went
// there earlier.
void clashes(const Json& was, const Json& is, const Json& layer, const std::vector<string>& known, const string& path, std::vector<string>& names) {
    if (layer.kind == Json::Kind::Object) {
        static const Json none;
        for (const auto& [name, value] : layer.members) {
            const Json* before = json::find(was, name);
            const Json* now = json::find(is, name);
            clashes(before ? *before : none, now ? *now : none, value, known, path.empty() ? name : path + "." + name, names);
        }
        return;
    }
    if (layer.kind == Json::Kind::Null || alike(is, layer)) return;
    if (alike(was, is) && std::find(known.begin(), known.end(), path) == known.end()) return;
    names.push_back(path);
}

}  // namespace

// Takes in the settings file as the listing shows it, or its absence. False when it should be tried again.
bool Folder::read_settings(std::optional<Stamp> found) {
    if (!found) {
        stamp_ = {};
        take_text("");
        return true;
    }
    if (*found == stamp_) return true;
    const string path = path_of(file_);
    if (!opening_ && !options_.disk->finished(path)) return false;
    string bytes;
    if (const Error e = options_.disk->read(path, LONGEST_TEXT, bytes)) {
        blame({0, 0, e == TOO_LONG ? "is over 1 MB" : "cannot be read: " + in_words(e)});
        // Too long will still be too long in a moment; anything else may pass.
        if (e != TOO_LONG) return false;
        stamp_ = *found;
        return true;
    }
    stamp_ = *found;
    if (const auto text = text_of(bytes)) {
        take_text(*text);
    } else {
        blame({0, 0, "is not text"});
    }
    return true;
}

void Folder::blame(Fault fault) {
    if (fault == fault_) return;
    fault_ = std::move(fault);
    news_ = true;
}

// Uses `text` if it is a good settings file, and otherwise says where it is not and keeps the last one.
void Folder::take_text(const string& text) {
    core::Misread why;
    auto file = core::read_show(text, why);
    if (!file) {
        const auto [line, col] = json::line_of(text, why.at);
        blame({line, col, std::move(why.why)});
        return;
    }
    blame({});
    if (text == text_) return;
    weigh(text);
    text_ = text;
    auto both = json::resolve(text, changes_, why);
    adopt(std::move(both ? *both : *file));
}

// Notes where `text`, about to take the place of the last good one, has something new under one of the changes.
void Folder::weigh(string_view text) {
    std::vector<string> names;
    clashes(value_of(text_), value_of(text), changes_, clashes_, "", names);
    if (names == clashes_) return;
    clashes_ = std::move(names);
    news_ = true;
}

void Folder::adopt(core::Show show) {
    if (show == show_) return;
    restyled_ |= show.themes != show_.themes || show.patterns != show_.patterns;
    show_ = std::move(show);
    reset_show_ = true;
    news_ = true;
}

bool Folder::changed() const { return says_something(changes_); }

std::optional<string> Folder::change(const Json& patch) {
    Json next = core::overlay(changes_, patch);
    // Taking back the last change leaves nothing.
    if (next.kind == Json::Kind::Null) next = json::object();
    core::Misread why;
    auto show = json::resolve(text_, next, why);
    if (!show) return std::move(why.why);
    changes_ = std::move(next);
    if (!clashes_.empty()) weigh(text_);
    adopt(std::move(*show));
    return {};
}

void Folder::reset() {
    changes_ = json::object();
    news_ |= !clashes_.empty();
    clashes_.clear();
    core::Misread why;
    if (auto show = json::resolve(text_, changes_, why)) adopt(std::move(*show));
}

std::optional<string> Folder::save() {
    if (!changed()) return {};
    const auto broken = [&] { return file_ + (fault_.line ? ":" + std::to_string(fault_.line) + ":" + std::to_string(fault_.col) + ": " : " ") + fault_.why + ". Put that right first, then save."; };
    if (!fault_.why.empty()) return broken();
    const string path = path_of(file_);
    string bytes;
    if (const Error e = options_.disk->read(path, LONGEST_TEXT, bytes); e && !not_there(e)) {
        return file_ + (e == TOO_LONG ? " is over 1 MB" : " cannot be read: " + in_words(e));
    }
    const auto on_disk = text_of(bytes);
    if (!on_disk) return file_ + " is not text. Put that right first, then save.";
    const bool same = *on_disk == text_;
    // Here before the watch was: take it in, so that this is asked once and not twice.
    if (!same) take_text(*on_disk);
    if (!fault_.why.empty()) return broken();
    if (!clashes_.empty()) {
        string names;
        for (const string& c : clashes_) names += (names.empty() ? "" : ", ") + c;
        clashes_.clear();
        news_ = true;
        return file_ + " was also changed outside trance. Save again to replace what was written there for " + names + ".";
    }
    if (!same) return file_ + " has just changed on disk. Look at the result, then save again.";
    const string text = core::merged(text_, changes_);
    if (text.size() > LONGEST_TEXT) return "With these changes " + file_ + " is over 1 MB, which is more than trance reads. It was left alone.";
    // Never write a file that would not read back as exactly what is playing.
    core::Misread why;
    if (const auto back = core::read_show(text, why); !back || *back != show_) return file_ + " could not be put together correctly, so it was left alone.";
    if (const Error e = options_.disk->replace(path, text)) return file_ + " could not be written: " + in_words(e);
    text_ = text;
    changes_ = json::object();
    return {};
}

}  // namespace show
