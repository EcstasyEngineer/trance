#include "engine/pace.h"

#include <algorithm>
#include <cmath>

namespace engine {

namespace {

constexpr std::uint32_t LEARN = 60;
// How far from fitting still counts as fitting, and how far the clocks may drift apart before a frame makes up for it.
constexpr double NEARLY = 0.03;
constexpr double DRIFT = 0.25;
// How much of its distance from the real clock the even one makes up for in a frame.
constexpr double PULL = 0.02;

}  // namespace

std::uint32_t Pace::ticks(double seconds, std::uint32_t fps) {
    const double rate = fps;
    learn(seconds);
    due_ += seconds * rate;
    ++since_;
    const double step = usual_ * rate;
    double now = std::floor(std::max(due_, 0.0));
    bool fits = true;
    if (step > 0.0) {
        const double many = std::max(std::round(step), 1.0);
        const double every = std::max(std::round(1.0 / step), 1.0);
        fits = std::abs(step * every / many - 1.0) < NEARLY;
        if (seconds >= 1.5 * usual_) {
            even_ = due_;
        } else if (fits) {
            const double planned = since_ >= every ? many : 0.0;
            const double left = due_ - planned;
            if (left >= -DRIFT * many && left < 1.0 + DRIFT * many) now = planned;
            even_ = due_;
        } else {
            even_ += step;
            even_ += (due_ - even_) * PULL;
            if (std::abs(due_ - even_) > 0.75) even_ = due_;
            now = std::floor(std::max(even_, 0.0));
        }
    }
    due_ -= now;
    even_ -= now;
    ahead_ = fits ? 0.0 : std::clamp(even_, 0.0, 0.999);
    if (now > 0.0) since_ = 0;
    return static_cast<std::uint32_t>(now);
}

// A slow average, so that one late frame does not change it.
void Pace::learn(double seconds) {
    double s = seconds;
    if (seen_ < LEARN) {
        ++seen_;
    } else {
        s = std::clamp(s, 0.5 * usual_, 1.5 * usual_);
    }
    usual_ += (s - usual_) / seen_;
}

}  // namespace engine
