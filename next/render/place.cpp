#include "render/place.h"

#include <algorithm>
#include <cmath>

namespace render {

Colour colour_of(std::string_view s) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return {};
    float part[4] = {0, 0, 0, 1};
    for (std::size_t i = 1; i < s.size(); i += 2) {
        int v = 0;
        for (const char c : s.substr(i, 2)) {
            const char low = static_cast<char>(c | 32);
            if (c >= '0' && c <= '9') v = v * 16 + c - '0';
            else if (low >= 'a' && low <= 'f') v = v * 16 + low - 'a' + 10;
            else return {};
        }
        part[i / 2] = static_cast<float>(v) / 255.0f;
    }
    return {part[0], part[1], part[2], part[3]};
}

Style style_of(const core::Show& s) { return {s.zoom, colour_of(s.spiral.a), colour_of(s.spiral.b), colour_of(s.words.colour), colour_of(s.words.shadow)}; }

std::optional<Place> place(float far_plane, float eye, float origin, float zoom, float sx, float sy, float x, float y) {
    if (!(zoom >= -0.0001f && zoom <= 1.0001f)) return std::nullopt;
    const float w = far_plane - zoom * (far_plane - 1.0f), k = (1.0f - origin) * far_plane + origin;
    return Place{k * sx / w, k * sy / w, (k * x - eye) / w, k * y / w};
}

std::pair<float, float> tile_size(const core::Picture& p, const View& v) {
    const float x = static_cast<float>(p.width) / static_cast<float>(v.width), y = static_cast<float>(p.height) / static_cast<float>(v.height);
    const float shrink = v.eye ? 2.5f : 1.0f;
    return {std::min(1.0f, x / y) / shrink, std::min(1.0f, y / x) / shrink};
}

float cover(float far_plane, float origin, float zoom) {
    const float k = ((1.0f - origin) * far_plane + origin) / (far_plane - zoom * (far_plane - 1.0f));
    return std::max(0.0625f, std::min(1.0f, k));
}

float tiles(float size, float reach) {
    const float n = std::max(1.0f, std::ceil((reach / size + 1.0f) / 2.0f));
    // Rounding can be one off either way.
    if (size * (2.0f * n - 1.0f) < reach) return n + 1.0f;
    if (n > 1.0f && size * (2.0f * n - 3.0f) >= reach) return n - 1.0f;
    return n;
}

Colour quantise(const Colour& c, float alpha) {
    const auto step = [](float x) { return std::floor(std::max(0.0f, std::min(1.0f, x)) * 255.0f) / 255.0f; };
    return {step(c.r), step(c.g), step(c.b), std::floor(step(c.a) * 255.0f * alpha + 0.001f) / 255.0f};
}

float title_scale(float width, float height, const View& v) {
    return std::min((v.eye ? 0.375f : 0.625f) / (width / static_cast<float>(v.width)), (1.0f / 3.0f) / (height / static_cast<float>(v.height)));
}

Rows compose(const glyphs::Font& font, const std::vector<std::string>& lines, const View& v, std::vector<glyphs::Corner>& out) {
    out.clear();
    if (lines.empty() || !v.width || !v.height) return {};
    const float target = row_height(v), high = static_cast<float>(v.height);
    std::size_t next = 0;
    float first = 0;
    // Joins lines until the row is as wide as the view, and sets it `down` below the middle.
    const auto row = [&](float down) {
        glyphs::Setter s(font, glyphs::Kind::Small, out);
        for (int i = 0; i < 64; ++i) {
            s.add(" ");
            s.add(lines[next]);
            next = (next + 1) % lines.size();
            // Text without ink divides nothing by nothing, and that must stop here too.
            if (!(s.width() / static_cast<float>(v.width) * target / (s.height() / high) < 1.0f)) break;
        }
        if (first == 0) first = s.height();
        s.centre(down);
        return s.width() != 0 && s.height() != 0;
    };
    if (!row(0)) {
        out.clear();
        return {};
    }
    const Rows r{target / (first / high), out.size()};
    const float gap = 2.0f * target + 1.0f / 512.0f;
    for (float i = 1; (i - 1.0f) * 2.0f * target < 1.0f; ++i)
        for (const float side : {1.0f, -1.0f}) row(-side * i * gap * high / (2.0f * r.scale));
    return r;
}

}  // namespace render
