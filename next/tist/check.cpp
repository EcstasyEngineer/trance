// `check`: everything wrong with a show, found the way the player finds it but without playing.
#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <thread>

#include "lang/lang.h"
#include "media/media.h"
#include "tist/commands.h"
#include "tist/files.h"
#include "tist/sight.h"
#include "trance/open_show.h"
#include "webm/webm.h"
#include "wire/wire.h"

namespace tist {

namespace {

using media::Bytes;
using Notes = std::vector<core::Note>;

// Files read at the same time.
constexpr unsigned HANDS = 8;
// Frames of a film that are looked at. Going through whole ones would take longer than watching them all.
constexpr int FRAMES = 60;
// Pictures need no more to tell whether they are whole.
constexpr std::uint32_t SIDE = 64;
constexpr std::size_t MEMORY = std::size_t{1} << 30;

// Adds what is wrong with one pattern, and gives what it lets be steered.
std::vector<core::Input> pattern_faults(const string& file, string_view source, Notes& notes) {
    lang::Error why;
    if (auto p = lang::read(source, why)) return std::move(p->inputs);
    notes.push_back({file, why.line, why.col, why.message});
    return {};
}

// Values for inputs that no pattern has, or that every pattern with that name would cut short.
void input_faults(const core::Show& s, const std::vector<std::pair<string, core::Input>>& inputs, const string& file, Notes& notes) {
    for (const auto& [name, x] : s.inputs) {
        Strings all;
        const std::pair<string, core::Input>* first = nullptr;
        bool fits = false;
        for (const auto& i : inputs) {
            if (!contains(all, i.second.name)) all.push_back(i.second.name);
            if (i.second.name != name) continue;
            if (!first) first = &i;
            fits |= x >= i.second.low && x <= i.second.high;
        }
        if (!first) {
            const string near_one = nearest(name, all);
            notes.push_back({.file = file, .text = "inputs." + name + ": no pattern reads it" + (near_one.empty() ? "" : "; did you mean " + near_one + "?")});
        } else if (!fits) {
            const core::Input& i = first->second;
            const auto says = [&](double v) { return amount(static_cast<float>(v), i.time); };
            notes.push_back({.file = file, .text = "inputs." + name + " is " + says(x) + ", but it goes from " + says(i.low) + " to " + says(i.high) + " in " + first->first});
        }
    }
}

bool starts(Bytes d, string_view mark) { return d.size() >= mark.size() && std::equal(mark.begin(), mark.end(), d.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; }); }

// Where `mark` begins for the last time, or the end.
std::size_t last_at(Bytes d, string_view mark) {
    const string_view all(reinterpret_cast<const char*>(d.data()), d.size());
    const std::size_t at = all.rfind(mark);
    return at == all.npos ? d.size() : at;
}

// Whether a PNG or a JPEG lacks its end, which both of them mark. Such a file still shows its upper part.
bool cut_short(Bytes d) {
    if (starts(d, "\x89PNG")) return last_at(d, "IEND") == d.size();
    if (!starts(d, "\xff\xd8")) return false;
    // The preview that many cameras put in front has an end of its own.
    const std::size_t data = last_at(d, "\xff\xda"), end = last_at(d, "\xff\xd9");
    return data != d.size() && (end == d.size() || end < data);
}

// A font starts with a list of its parts, and each has to be inside the file.
bool font_whole(Bytes d) {
    if (d.size() < 12 || !(starts(d, string_view("\0\1\0\0", 4)) || starts(d, "OTTO") || starts(d, "true"))) return false;
    const std::size_t count = std::size_t{d[4]} * 256 + d[5];
    if (!count || 12 + count * 16 > d.size()) return false;
    const auto word = [&](std::size_t k) { return std::uint64_t{d[k]} << 24 | std::uint64_t{d[k + 1]} << 16 | std::uint64_t{d[k + 2]} << 8 | d[k + 3]; };
    for (std::size_t i = 0; i < count; ++i) {
        if (word(12 + i * 16 + 8) + word(12 + i * 16 + 12) > d.size()) return false;
    }
    return true;
}

struct File {
    HANDLE at;
    explicit File(const string& path) : at(CreateFileW(wire::wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr)) {}
    ~File() { if (at != INVALID_HANDLE_VALUE) CloseHandle(at); }
    File(const File&) = delete;
    std::uint64_t size() const {
        LARGE_INTEGER n{};
        return GetFileSizeEx(at, &n) ? static_cast<std::uint64_t>(n.QuadPart) : 0;
    }
    bool read(std::uint64_t from, std::size_t len, std::uint8_t* to) const {
        while (len) {
            OVERLAPPED o{};
            o.Offset = static_cast<DWORD>(from);
            o.OffsetHigh = static_cast<DWORD>(from >> 32);
            DWORD got = 0;
            if (!ReadFile(at, to, static_cast<DWORD>(std::min<std::size_t>(len, 1u << 30)), &got, &o) || !got) return false;
            from += got;
            to += got;
            len -= got;
        }
        return true;
    }
};

string film_fault(const File& file) {
    const auto fetch = [&](std::uint64_t at, std::size_t len, std::uint8_t* to) { return file.read(at, len, to); };
    webm::Fault why{};
    const auto film = webm::Film::open(file.size(), SIDE, MEMORY, fetch, why);
    if (!film) return webm::text(why);
    media::Buffer sheet;
    webm::Frame frame;
    for (int i = 0; i < FRAMES; ++i) {
        why = webm::Fault::None;
        if (film->next(sheet, frame, fetch, why)) continue;
        if (why != webm::Fault::None) return webm::text(why);
        break;
    }
    return film->fault() == webm::Fault::None ? "" : string("plays, but not all of it: ") + webm::text(film->fault());
}

// What keeps a file from being shown, or nothing.
string file_fault(const string& path, string_view name, show::Kind kind) {
    const File file(path);
    if (file.at == INVALID_HANDLE_VALUE) return "cannot be read: " + show::in_words(GetLastError());
    if (show::extension(name) == "webm") return film_fault(file);
    const std::uint64_t size = file.size();
    if (!size) return "is empty";
    if (size > MEMORY) return "is too large";
    media::Buffer d(static_cast<std::size_t>(size));
    if (!file.read(0, d.size(), d.data())) return "cannot be read: " + show::in_words(GetLastError());
    const media::Wish wish{.side = [](std::uint32_t, std::uint32_t) { return SIDE; }};
    media::Error e;
    const Bytes all(d.data(), d.size());
    if (kind == show::Kind::Font) return font_whole(all) ? "" : "is not a font, or is cut short";
    if (kind == show::Kind::Clip) {
        const auto fetch = [&](std::uint64_t at, std::size_t len, std::uint8_t* to) {
            if (at > d.size() || len > d.size() - at) return false;
            std::copy_n(all.begin() + static_cast<std::ptrdiff_t>(at), len, to);
            return true;
        };
        auto gif = media::Gif::open(size, wish, fetch, e);
        return !gif ? e.text() : gif->next(fetch) ? "" : "is damaged";
    }
    const bool cut = cut_short(all);
    if (!media::load(std::move(d), wish, e)) return e.text();
    return cut ? "is cut short; what is there is shown" : "";
}

}  // namespace

std::vector<core::Note> check(const string& path) {
    Notes notes;
    if (show::kind_of(path) == show::Kind::Pattern) {
        pattern_faults(path, read_text(path), notes);
        return notes;
    }
    string why;
    const auto folder = trance::open_show(whole_path(path), why);
    if (!folder) fail(why);
    do {
        folder->poll();
    } while (folder->more());
    notes = folder->notes();
    std::vector<std::pair<string, core::Input>> inputs;
    for (const auto& p : folder->patterns()) {
        if (!p) continue;
        Notes none;
        for (core::Input& i : pattern_faults(p->name, p->source, none)) inputs.emplace_back(p->name, std::move(i));
    }
    input_faults(folder->show(), inputs, folder->file(), notes);

    std::vector<std::pair<const core::catalog::File*, show::Kind>> files;
    std::set<std::uint32_t> seen;
    for (const auto& t : folder->themes()) {
        if (!t) continue;
        // A theme that inherits lists its parent's files too.
        const auto add = [&](const std::vector<core::catalog::File>& all, show::Kind kind) {
            for (const auto& f : all) if (seen.insert(f.id).second) files.emplace_back(&f, kind);
        };
        add(t->pictures, show::Kind::Picture);
        add(t->clips, show::Kind::Clip);
        add(t->fonts, show::Kind::Font);
    }
    Notes found;
    std::mutex lock;
    std::atomic<std::size_t> next = 0;
    std::vector<std::thread> hands;
    for (std::size_t i = 0; i < std::min<std::size_t>(HANDS, files.size()); ++i) {
        hands.emplace_back([&] {
            for (std::size_t k; (k = next++) < files.size();) {
                const string& name = files[k].first->path;
                string fault = file_fault(folder->root() + "/" + name, name, files[k].second);
                if (fault.empty()) continue;
                const std::lock_guard hold(lock);
                found.push_back({.file = name, .text = std::move(fault)});
            }
        });
    }
    for (std::thread& t : hands) t.join();
    std::sort(found.begin(), found.end(), [](const core::Note& a, const core::Note& b) { return a.file < b.file; });
    notes.insert(notes.end(), found.begin(), found.end());
    return notes;
}

}  // namespace tist
