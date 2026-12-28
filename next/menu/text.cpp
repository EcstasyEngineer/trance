#include "menu/text.h"

#include <Windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace menu {

using std::string;
using std::string_view;

namespace {

char lower(char b) { return b >= 'A' && b <= 'Z' ? static_cast<char>(b + 32) : b; }

string from_code_page(string_view bytes, UINT page) {
    const int n = static_cast<int>(bytes.size());
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(page, 0, bytes.data(), n, nullptr, 0)), L'\0');
    MultiByteToWideChar(page, 0, bytes.data(), n, w.data(), static_cast<int>(w.size()));
    return narrow(w);
}

}  // namespace

std::wstring wide(string_view s) {
    const int n = static_cast<int>(s.size());
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), n, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), n, w.data(), static_cast<int>(w.size()));
    return w;
}
string narrow(std::wstring_view s) {
    const int n = static_cast<int>(s.size());
    string out(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), n, nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), n, out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

string hex_of(Rgba c) {
    string s = "#";
    const auto put = [&](unsigned b) {
        s += "0123456789ABCDEF"[b >> 4];
        s += "0123456789ABCDEF"[b & 15];
    };
    put(c.r), put(c.g), put(c.b);
    if (c.a != 255) put(c.a);
    return s;
}

std::optional<Rgba> colour_of(string_view text) {
    text = trim(text);
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) return {};
    std::uint32_t v = 0;
    const auto [end, why] = std::from_chars(text.data(), text.data() + text.size(), v, 16);
    if (why != std::errc{} || end != text.data() + text.size()) return {};
    if (text.size() == 6) v = v << 8 | 255;
    return Rgba{static_cast<std::uint8_t>(v >> 24), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)};
}

string_view trim(string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n");
    if (from == string_view::npos) return {};
    return s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

string join(const std::vector<string>& all, string_view between) {
    string s;
    for (size_t i = 0; i < all.size(); ++i) {
        if (i > 0) s += between;
        s += all[i];
    }
    return s;
}

bool same_letters(string_view a, string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

string fixed_text(float x, int places) {
    double scale = 1;
    for (int i = 0; i < places; ++i) scale *= 10;
    const double whole = std::round(std::abs(static_cast<double>(x)) * scale);
    // A pattern may read any number as an input, and the largest do not fit an integer.
    if (!(whole < 1e18)) return x < 0 ? "-huge" : "huge";
    const auto n = static_cast<std::uint64_t>(whole), unit = static_cast<std::uint64_t>(scale);
    string s = (x < 0 && n > 0 ? "-" : "") + std::to_string(n / unit);
    if (places > 0) {
        const string rest = std::to_string(n % unit);
        s += '.' + string(static_cast<size_t>(places) - rest.size(), '0') + rest;
    }
    return s;
}

string plain(float x) {
    string s = fixed_text(x, 3);
    if (s.find('.') == string::npos) return s;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.ends_with('.')) s.pop_back();
    return s;
}

string time_words(float seconds) {
    const auto n = static_cast<std::uint64_t>(std::round(std::max(seconds, 0.0f)));
    if (n < 60) return (seconds < 10 ? plain(seconds) : std::to_string(n)) + " s";
    return std::to_string(n / 60) + " min" + (n % 60 ? " " + std::to_string(n % 60) + " s" : "");
}

string_view drone_name(const std::vector<core::Tone>& bed) {
    if (bed.empty()) return "none";
    for (const core::Drone& d : core::DRONES)
        if (bed == core::tones_of(d)) return d.name;
    return "your own";
}

bool matches(string_view name, string_view filter) {
    return std::search(name.begin(), name.end(), filter.begin(), filter.end(), [](char a, char b) { return lower(a) == lower(b); }) != name.end() || filter.empty();
}

string tail(string_view path, size_t most) {
    if (path.size() <= most) return string(path);
    size_t at = path.size() - most;
    while (at < path.size() && (path[at] & 0xC0) == 0x80) ++at;
    return "…" + string(path.substr(at));
}

std::optional<float> parse_number(string_view text) {
    text = trim(text);
    if (text.starts_with('+')) text.remove_prefix(1);
    float x = 0;
    const auto [end, why] = std::from_chars(text.data(), text.data() + text.size(), x);
    if (why != std::errc{} || end != text.data() + text.size() || !std::isfinite(x)) return {};
    return x;
}

std::optional<std::uint32_t> parse_weight(string_view text) {
    text = trim(text);
    std::uint64_t n = 0;
    const auto [end, why] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (why != std::errc{} || end != text.data() + text.size()) return {};
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(n, 1000));
}

bool glob(string_view entry, string_view name) {
    size_t e = 0, n = 0, star = string_view::npos, back = 0;
    while (n < name.size()) {
        if (e < entry.size() && entry[e] == '*') {
            star = e++;
            back = n;
        } else if (e < entry.size() && (entry[e] == '?' || lower(entry[e]) == lower(name[n]))) {
            const bool one = entry[e++] == '?';
            ++n;
            // One character, however many bytes it has.
            while (one && n < name.size() && (name[n] & 0xC0) == 0x80) ++n;
        } else if (star != string_view::npos) {
            e = star + 1;
            n = ++back;
        } else {
            return false;
        }
    }
    while (e < entry.size() && entry[e] == '*') ++e;
    return e == entry.size();
}

const string* skipped_by(const std::vector<string>& skip, string_view name) {
    for (const string& s : skip)
        if (glob(s, name)) return &s;
    return nullptr;
}

string text_of(string_view bytes) {
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) {
        const size_t low = bytes[0] == '\xFF' ? 0 : 1;
        std::wstring w;
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const auto unit = static_cast<wchar_t>(static_cast<unsigned char>(bytes[i + low]) | static_cast<unsigned char>(bytes[i + 1 - low]) << 8);
            if (unit != 0) w += unit;
        }
        return narrow(w);
    }
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    if (bytes.empty()) return {};
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0) > 0) return string(bytes);
    return from_code_page(bytes, 1252);
}

Kind kind_of(string_view name) {
    const size_t dot = name.rfind('.');
    if (dot == string_view::npos) return Kind::Other;
    const string_view ending = name.substr(dot + 1);
    static constexpr std::pair<string_view, Kind> KINDS[] = {{"jpg", Kind::Picture}, {"jpeg", Kind::Picture}, {"jpe", Kind::Picture}, {"jfif", Kind::Picture}, {"png", Kind::Picture}, {"bmp", Kind::Picture}, {"dib", Kind::Picture}, {"webp", Kind::Picture},
        {"gif", Kind::Clip}, {"webm", Kind::Clip}, {"ttf", Kind::Font}, {"otf", Kind::Font}, {"txt", Kind::Words}, {"pattern", Kind::Pattern}};
    for (const auto& [e, kind] : KINDS)
        if (same_letters(e, ending)) return kind;
    return Kind::Other;
}

}  // namespace menu
