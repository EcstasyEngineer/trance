// What to film, as somebody types it. blood/film/plan.blood is the reference.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace film {

struct Plan {
    // The show's folder, or a settings file in it.
    std::string show;
    std::string film;
    std::uint64_t seconds = 0;
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    // Pictures a second.
    std::uint32_t fps = 60;
    std::uint32_t quality = 80;
    // Another number is another film of the same show.
    std::uint64_t seed = 1;
    bool replace = false;

    std::uint64_t pictures() const { return seconds * fps; }
    bool operator==(const Plan&) const = default;
};

extern const std::string_view HELP;

// Or nothing, and why.
std::optional<Plan> plan(const std::vector<std::string>& words, std::string& why);

// `1:05`, or `1:01:05`.
std::string clock(std::uint64_t seconds);
// `done` of `all` pictures in `ns`.
std::string progress(std::uint64_t done, std::uint64_t all, std::uint32_t fps, std::uint64_t ns);

}  // namespace film
