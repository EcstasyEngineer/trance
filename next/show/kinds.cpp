#include "show/kinds.h"

#include <algorithm>
#include <span>

#include "json/json.h"
#include "show/disk.h"

namespace show {

using std::string;
using std::string_view;

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool among(string_view word, std::span<const string_view> all) { return std::find(all.begin(), all.end(), word) != all.end(); }

constexpr string_view PICTURES[] = {"jpg", "jpeg", "jpe", "jfif", "png", "bmp", "dib", "webp"};
constexpr string_view JUNK[] = {"", "json", "session", "cfg", "ini", "log", "db", "md", "markdown", "url", "lnk", "bak", "tmp", "temp", "swp", "swx", "part", "partial", "crdownload", "download"};
constexpr string_view SOUNDS[] = {"mp3", "ogg", "oga", "opus", "flac", "wav", "aif", "aiff", "m4a", "aac", "wma", "mid", "midi"};

// Past the whole character at `i`.
std::size_t after(string_view s, std::size_t i) {
    ++i;
    while (i < s.size() && (s[i] & 0xC0) == 0x80) ++i;
    return i;
}

// `*` is any run of characters and `?` is any one. Steps back only to the latest `*`, so no rule is slow.
bool fits(string_view name, string_view rule) {
    std::size_t n = 0, r = 0, star = string_view::npos, from = 0;
    while (n < name.size()) {
        if (r < rule.size() && rule[r] == '*') {
            star = r++;
            from = n;
        } else if (r < rule.size() && rule[r] == '?') {
            n = after(name, n);
            ++r;
        } else if (r < rule.size() && lower(rule[r]) == lower(name[n])) {
            ++n;
            ++r;
        } else if (star == string_view::npos) {
            return false;
        } else {
            n = ++from;
            r = star + 1;
        }
    }
    while (r < rule.size() && rule[r] == '*') ++r;
    return r == rule.size();
}

bool good_utf8(string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t size = json::char_size(s, i);
        if (!size) return false;
        i += size;
    }
    return true;
}

void put(string& out, std::uint32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | c >> 6);
        out += static_cast<char>(0x80 | (c & 63));
    } else {
        out += static_cast<char>(0xE0 | c >> 12);
        out += static_cast<char>(0x80 | (c >> 6 & 63));
        out += static_cast<char>(0x80 | (c & 63));
    }
}

// Windows code page 1252, 0x80 to 0x9F. The rest of it is Latin-1, where the byte is the character.
constexpr std::uint16_t WESTERN[32] = {0x20AC, 0x81,   0x201A, 0x192,  0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
                                       0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};

string_view trimmed(string_view s) {
    const auto blank = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

// Bytes of `phrase` that are shown.
std::size_t fitting(string_view phrase) {
    std::size_t letters = 0, space = 0;
    for (std::size_t i = 0; i < phrase.size(); i = after(phrase, i)) {
        if (phrase[i] == ' ') space = i;
        if (letters++ == LONGEST_PHRASE) return space ? space : i;
    }
    return phrase.size();
}

string in_two(string_view phrase) {
    std::size_t letters = 0;
    for (std::size_t i = 0; i < phrase.size(); i = after(phrase, i)) ++letters;
    string out;
    out.reserve(phrase.size() + 4);
    std::size_t best = string::npos, nearest = letters, n = 0;
    for (std::size_t i = 0; i < phrase.size(); ++n) {
        const std::size_t next = after(phrase, i);
        const auto c = static_cast<unsigned char>(phrase[i]);
        if (c == ' ') {
            const std::size_t off = n * 2 > letters ? n * 2 - letters : letters - n * 2;
            if (off <= nearest) {
                nearest = off;
                best = out.size();
            }
        }
        // Letters with capitals have at most three bytes.
        if (next - i > 3) {
            out += phrase.substr(i, next - i);
        } else {
            std::uint32_t point = next - i == 1 ? c : c & (0x7Fu >> (next - i));
            for (std::size_t k = i + 1; k < next; ++k) point = point << 6 | (phrase[k] & 0x3F);
            put(out, upper(point));
        }
        i = next;
    }
    if (best != string::npos) out[best] = '\n';
    return out;
}

}  // namespace

string extension(string_view name) {
    const std::size_t dot = name.rfind('.');
    if (dot == name.npos) return {};
    string end(name.substr(dot + 1));
    for (char& c : end) c = lower(c);
    return end;
}

Kind kind_of(string_view name) {
    if (name.ends_with('~')) return Kind::Junk;
    const string end = extension(name);
    if (among(end, PICTURES)) return Kind::Picture;
    if (end == "gif" || end == "webm") return Kind::Clip;
    if (end == "ttf" || end == "otf") return Kind::Font;
    if (end == "txt") return Kind::Words;
    if (end == "pattern") return Kind::Pattern;
    return among(end, JUNK) ? Kind::Junk : Kind::Unreadable;
}

bool is_sound(string_view ending) { return among(ending, SOUNDS); }

bool same_name(string_view a, string_view b) {
    const auto plain = [](char c) { return c == '\\' ? '/' : lower(c); };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return plain(x) == plain(y); });
}

bool skipped(string_view name, const std::vector<string>& rules) {
    return std::any_of(rules.begin(), rules.end(), [&](const string& rule) { return fits(name, rule); });
}

std::optional<string> text_of(string_view bytes) {
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) {
        const std::size_t low = bytes[0] == '\xFF' ? 0 : 1;
        std::wstring units;
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const auto unit = static_cast<wchar_t>(static_cast<unsigned char>(bytes[i + low]) | static_cast<unsigned char>(bytes[i + 1 - low]) << 8);
            if (unit) units += unit;
        }
        string out;
        if (!narrow(units, out)) return {};
        return out;
    }
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    if (good_utf8(bytes)) return string(bytes);
    string out;
    out.reserve(bytes.size() + 16);
    for (const char b : bytes) {
        const auto c = static_cast<unsigned char>(b);
        put(out, c >= 0x80 && c < 0xA0 ? WESTERN[c - 0x80] : c);
    }
    return out;
}

std::vector<string> phrases(string_view text, std::size_t& cut) {
    std::vector<string> all;
    for (std::size_t from = 0; from <= text.size();) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        string_view phrase = trimmed(text.substr(from, end - from));
        from = end + 1;
        if (phrase.empty()) continue;
        const std::size_t shown = fitting(phrase);
        cut += shown < phrase.size();
        all.push_back(in_two(trimmed(phrase.substr(0, shown))));
    }
    return all;
}

std::uint32_t upper(std::uint32_t c) {
    const auto in = [&](std::uint32_t low, std::uint32_t high) { return c >= low && c <= high; };
    if (in('a', 'z') || (in(0xE0, 0xFE) && c != 0xF7) || (in(0x3B1, 0x3CB) && c != 0x3C2) || in(0x430, 0x44F)) return c - 32;
    if (c < 0x80) return c;
    if (in(0x450, 0x45F)) return c - 80;
    if (c == 0x131) return 'I';
    // Capital and small letter side by side, the capital first: at even places, and in the second list at odd ones.
    const bool even = in(0x100, 0x137) || in(0x14A, 0x177) || in(0x460, 0x481) || in(0x48A, 0x4BF) || in(0x4D0, 0x52F) || in(0x1E00, 0x1E95) || in(0x1EA0, 0x1EFF);
    const bool odd = in(0x139, 0x148) || in(0x179, 0x17E) || in(0x4C1, 0x4CE);
    if ((even && c & 1) || (odd && !(c & 1))) return c - 1;
    switch (c) {
        case 0xB5: return 0x39C;
        case 0xFF: return 0x178;
        case 0x17F: return 'S';
        case 0x3AC: return 0x386;
        case 0x3AD:
        case 0x3AE:
        case 0x3AF: return c - 37;
        case 0x3C2: return 0x3A3;
        case 0x3CC: return 0x38C;
        case 0x3CD:
        case 0x3CE: return c - 63;
        case 0x4CF: return 0x4C0;
        default: return c;
    }
}

}  // namespace show
