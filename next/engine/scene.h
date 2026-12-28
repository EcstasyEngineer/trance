// What is on screen: the host of a pattern, between it and the bank of pictures and words. blood/engine/scene.blood is the reference.
#pragma once

#include <string>
#include <vector>

#include "core/random.h"
#include "core/scene.h"

namespace engine {

class Scene final : public core::Host {
public:
    Scene(core::Bank& bank, std::uint64_t seed);

    core::Frame frame;
    core::Bank& bank;
    core::Rng rng;
    // The show pins its words, which are shown whole.
    bool whole = false;
    // The spiral turns the other way.
    bool reverse = false;

    // Whether something with this chance happens now.
    bool chance(float share) { return rng.unit() < share; }
    // Another theme has come in: a new font one time in four for the title, and for the rest, and a new spiral three times in four.
    void restyle();
    // One that is missing is always drawn.
    void change_fonts();

    core::Picture get_image(bool second) override { return bank.image(second); }
    void change_film(bool second) override { bank.change_film(second); }
    void change_title(bool second) override;
    void change_rows(bool second) override;
    void change_caption(bool second) override;
    std::uint32_t random(std::uint32_t n) override { return static_cast<std::uint32_t>(rng.below(n)); }
    void turn_spiral(float amount) override;
    void draw_picture(core::Anim anim, core::Picture picture, float alpha, float origin, float zoom, core::Slot slot) override;
    void draw_title(const core::draw::Title& at) override;
    void draw_rows(const core::draw::Subtext& at) override;
    void draw_caption(float alpha, float origin) override;
    void draw_spiral() override;

private:
    void change_spiral();
    bool next_word();
    std::string& row(std::size_t i);

    // Rows that are not on screen now, kept for the room they have.
    std::vector<std::string> spare_;
    // The phrase that the title goes through word by word, and how far it is.
    std::string phrase_;
    std::size_t said_ = 0;
    // What the bank last gave, before it is put on one line.
    std::string pulled_;
    // Where the caption is.
    float x_ = 0.0f, y_ = 0.0f;
    float phase_ = 0.0f;
    std::uint32_t width_ = 60;
    std::uint32_t shape_ = 0;
};

}  // namespace engine
