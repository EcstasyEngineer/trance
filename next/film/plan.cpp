#include "film/plan.h"

#include <cmath>

namespace film {

const std::string_view HELP = R"(Makes a film of a show, with its drone.

  trance-render SHOW FILM.mp4 LENGTH

SHOW is the show's folder. LENGTH is like 90s, 5m or 1h30m. After that, if wanted:

  size 1920x1080   the film's width and height
  fps 60           pictures a second, up to 240
  quality 80       1 to 100: truer pictures, and a larger file
  seed 1           another number gives another film of the same show
  replace          write over a film of that name
)";

namespace {

// Longer is a slip of the finger.
constexpr std::uint64_t LONGEST = 86'400;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// A whole number, of digits alone.
std::optional<std::uint64_t> whole(std::string_view text) {
    if (text.empty() || text.size() > 18) return std::nullopt;
    std::uint64_t n = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        n = n * 10 + static_cast<std::uint64_t>(c - '0');
    }
    return n;
}

// Seconds in `90`, `90s`, `5m` or `1h30m`.
std::optional<std::uint64_t> length(std::string_view text) {
    std::uint64_t sum = 0, n = 0;
    int digits = 0;
    // Each unit is smaller than the one before.
    std::uint64_t above = UINT64_MAX;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            n = n * 10 + static_cast<std::uint64_t>(c - '0');
            if (++digits > 6) return std::nullopt;
            continue;
        }
        const char u = lower(c);
        const std::uint64_t unit = u == 'h' ? 3600 : u == 'm' ? 60 : u == 's' ? 1 : 0;
        if (unit == 0 || unit >= above || digits == 0) return std::nullopt;
        above = unit;
        sum += n * unit;
        n = 0;
        digits = 0;
    }
    if (digits > 0 && above != UINT64_MAX) return std::nullopt;
    sum += n;
    if (sum == 0 || sum > LONGEST) return std::nullopt;
    return sum;
}

// H.264 goes no further than 4096.
bool size(std::string_view text, Plan& p) {
    const std::size_t x = text.find('x');
    if (x == std::string_view::npos) return false;
    const auto w = whole(text.substr(0, x)), h = whole(text.substr(x + 1));
    if (!w || !h || *w < 32 || *h < 32 || *w > 4096 || *h > 4096) return false;
    p.width = static_cast<std::uint32_t>(*w);
    p.height = static_cast<std::uint32_t>(*h);
    return true;
}

std::string two(std::uint64_t n) { return (n < 10 ? "0" : "") + std::to_string(n); }

}  // namespace

std::optional<Plan> plan(const std::vector<std::string>& words, std::string& why) {
    const auto wrong = [&](std::string text) {
        why = std::move(text);
        return std::nullopt;
    };
    if (words.size() < 3) return wrong("A show, a film and a length are needed.");
    const auto seconds = length(words[2]);
    if (!seconds) return wrong("\"" + words[2] + "\" is not a length. Write it like 90s, 5m or 1h30m, up to 24h.");
    Plan p{.show = words[0], .film = words[1], .seconds = *seconds};
    std::string end = p.film.substr(p.film.size() - std::min<std::size_t>(p.film.size(), 4));
    for (char& c : end) c = lower(c);
    if (p.film.size() < 5 || end != ".mp4") return wrong("The film's name has to end in .mp4.");
    for (std::size_t i = 3; i < words.size(); ++i) {
        const std::string& name = words[i];
        if (name == "replace") {
            p.replace = true;
            continue;
        }
        const std::string value = ++i < words.size() ? words[i] : "";
        std::uint64_t low = 1, high = 0;
        if (name == "size") {
            if (!size(value, p)) return wrong("The size has to be like 1920x1080, each side 32 to 4096.");
            continue;
        } else if (name == "fps") {
            high = 240;
        } else if (name == "quality") {
            high = 100;
        } else if (name == "seed") {
            low = 0;
            high = UINT32_MAX;
        } else {
            return wrong("There is no \"" + name + "\" here.");
        }
        const auto n = whole(value);
        if (!n || *n < low || *n > high) return wrong("After " + name + " comes a number from " + std::to_string(low) + " to " + std::to_string(high) + ".");
        if (name == "seed") p.seed = *n;
        else (name == "fps" ? p.fps : p.quality) = static_cast<std::uint32_t>(*n);
    }
    return p;
}

std::string clock(std::uint64_t seconds) {
    const std::uint64_t h = seconds / 3600, m = seconds / 60 % 60, s = seconds % 60;
    return h > 0 ? std::to_string(h) + ":" + two(m) + ":" + two(s) : std::to_string(m) + ":" + two(s);
}

std::string progress(std::uint64_t done, std::uint64_t all, std::uint32_t fps, std::uint64_t ns) {
    std::string far = std::to_string(done * 100 / all) + "%, " + clock(done / fps) + " of " + clock(all / fps);
    if (done == 0 || ns < 1'000'000'000) return far;
    const double speed = static_cast<double>(done) * 1.0e9 / static_cast<double>(ns);
    return far + ", " + std::to_string(std::llround(speed)) + " pictures a second, " +
           clock(static_cast<std::uint64_t>(std::ceil(static_cast<double>(all - done) / speed))) + " left";
}

}  // namespace film
