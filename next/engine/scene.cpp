#include "engine/scene.h"

#include <cmath>

namespace engine {

namespace {

// How many phrases the rows behind the pictures are made of.
constexpr std::size_t ROWS = 16;
constexpr std::uint32_t SHAPES = 7;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// `text` on one line.
void flat(std::string& out, const std::string& text) {
    out.clear();
    for (const char c : text) out += c == '\n' ? ' ' : c;
}

}  // namespace

Scene::Scene(core::Bank& b, std::uint64_t seed) : bank(b), rng(seed) {
    frame.commands.reserve(64);
    frame.rows.reserve(ROWS);
    // Longer phrases make more room once.
    spare_.resize(ROWS);
    for (std::string& s : spare_) s.reserve(256);
    for (std::string* s : {&phrase_, &pulled_, &frame.title, &frame.caption}) s->reserve(256);
    for (std::string* s : {&frame.font, &frame.small_font}) s->reserve(512);
    change_spiral();
}

void Scene::change_spiral() {
    if (rng.below(4) == 0) return;
    shape_ = random(SHAPES);
    width_ = 360 / (1 + random(6));
}

void Scene::restyle() {
    change_fonts();
    change_spiral();
}

void Scene::change_fonts() {
    if (frame.font.empty() || rng.below(4) == 0) {
        frame.font.clear();
        bank.font(frame.font);
        ++frame.title_stamp;
    }
    if (frame.small_font.empty() || rng.below(4) == 0) {
        frame.small_font.clear();
        bank.font(frame.small_font);
        ++frame.rows_stamp;
        ++frame.caption_stamp;
    }
}

// The next word of the phrase, if it has one.
bool Scene::next_word() {
    while (said_ < phrase_.size() && is_space(phrase_[said_])) ++said_;
    const std::size_t from = said_;
    while (said_ < phrase_.size() && !is_space(phrase_[said_])) ++said_;
    frame.title.append(phrase_, from, said_ - from);
    return said_ > from;
}

void Scene::change_title(bool second) {
    ++frame.title_stamp;
    frame.title.clear();
    if (!whole && next_word()) return;
    phrase_.clear();
    said_ = 0;
    bank.phrase(second, core::Use::Title, phrase_);
    if (whole) {
        frame.title = phrase_;
        said_ = phrase_.size();
    } else {
        next_word();
    }
}

void Scene::change_rows(bool second) {
    ++frame.rows_stamp;
    std::size_t count = 0;
    for (std::size_t i = 0; i < (whole ? 1 : ROWS); ++i) {
        pulled_.clear();
        bank.phrase(second, core::Use::Rows, pulled_);
        if (!pulled_.empty()) flat(row(count++), pulled_);
    }
    while (frame.rows.size() > count) {
        spare_.push_back(std::move(frame.rows.back()));
        frame.rows.pop_back();
    }
}

// Row `i`, which may be one more than there are.
std::string& Scene::row(std::size_t i) {
    if (i == frame.rows.size()) {
        frame.rows.push_back(std::move(spare_.back()));
        spare_.pop_back();
    }
    return frame.rows[i];
}

void Scene::change_caption(bool second) {
    ++frame.caption_stamp;
    pulled_.clear();
    bank.phrase(second, core::Use::Caption, pulled_);
    flat(frame.caption, pulled_);
    // Clearly away from the last place, and off the middle row.
    const float x = x_;
    const float y = y_;
    while (std::abs(x_ - x) < 0.125f) {
        const float sign = random(2) == 0 ? 1.0f : -1.0f;
        x_ = sign * static_cast<float>(random(64)) / 128.0f;
    }
    while (std::abs(y_ - y) < 0.25f) {
        const float sign = random(2) == 0 ? 1.0f : -1.0f;
        y_ = sign * static_cast<float>(16 + random(112)) / 128.0f;
    }
}

void Scene::turn_spiral(float amount) {
    phase_ += (reverse ? amount : -amount) / (32.0f * std::sqrt(static_cast<float>(width_)));
    phase_ -= std::floor(phase_);
    if (!std::isfinite(phase_)) phase_ = 0.0f;
}

void Scene::draw_picture(core::Anim anim, core::Picture picture, float alpha, float origin, float zoom, core::Slot slot) {
    const core::Picture shown = bank.frame(picture, slot == core::Slot::Secondary, anim != core::Anim::None);
    if (shown.id != 0) frame.commands.push_back(core::draw::Picture{shown, alpha, origin, zoom, slot});
}

void Scene::draw_title(const core::draw::Title& at) {
    if (!frame.font.empty() && !frame.title.empty()) frame.commands.push_back(at);
}

void Scene::draw_rows(const core::draw::Subtext& at) {
    if (!frame.small_font.empty() && !frame.rows.empty()) frame.commands.push_back(at);
}

void Scene::draw_caption(float alpha, float origin) {
    if (!frame.small_font.empty() && !frame.caption.empty()) frame.commands.push_back(core::draw::SmallSubtext{alpha, origin, x_, y_});
}

void Scene::draw_spiral() { frame.commands.push_back(core::draw::Spiral{phase_, width_, shape_}); }

}  // namespace engine
