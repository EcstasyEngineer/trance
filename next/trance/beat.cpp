#include "trance/beat.h"

#include <algorithm>
#include <cmath>

namespace trance {

namespace {

// Frames that may wait in the driver's queue.
constexpr double QUEUE = 3.0;
// Frames after which a delay has not been made up for.
constexpr std::uint32_t SETTLED = 6;

double said_of(std::uint32_t hz) { return 1.0 / (hz ? hz : 60); }

}  // namespace

void Beat::find(std::uint32_t hz) {
    said_ = usual_ = said_of(hz);
    drift_ = least_ = ahead_ = 0;
    over_ = 0;
    young_ = 30;
}

void Beat::tune(std::uint32_t hz) {
    if (said_of(hz) != said_) find(hz);
}

// Seconds a refresh really takes. If frames come at half the display's rate or less, it is still the display's.
double Beat::period() const {
    const double many = std::max(std::round(usual_ / said_), 1.0);
    return std::abs(usual_ / said_ / many - 1.0) < 0.03 ? usual_ / many : usual_;
}

std::uint64_t Beat::step(std::uint64_t now) {
    if (!last_ || now <= last_) {
        last_ = now;
        owed_ = 0;
        least_ = drift_;
        over_ = 0;
        ahead_ = 0;
        return 0;
    }
    const double seconds = static_cast<double>(now - last_) / 1e9;
    last_ = now;
    usual_ += (std::clamp(seconds, 0.5 * usual_, 1.5 * usual_) - usual_) / 60.0;
    const double period = this->period();
    ahead_ = std::clamp(ahead_ + 1.0 - seconds / (said_ * 0.98), 0.0, QUEUE + 1.0);
    drift_ += seconds / period - 1.0;
    least_ = young_ ? drift_ : std::min(least_ + 0.002, drift_);
    if (young_) --young_;
    over_ = drift_ - least_ > 0.7 ? over_ + 1 : 0;
    if (over_ == SETTLED) {
        late_ += static_cast<std::uint64_t>(std::max(std::round(drift_ - least_), 1.0));
        least_ = drift_;
        over_ = 0;
    }
    owed_ += seconds;
    const double whole = std::round(owed_ / period);
    // What is left over is jitter. It must not add up, or it would flip a frame back and forth.
    owed_ = whole == 1.0 ? (owed_ - period) * 0.98 : 0.0;
    return static_cast<std::uint64_t>(whole * period * 1e9);
}

std::uint64_t Beat::spare() const { return ahead_ > QUEUE ? static_cast<std::uint64_t>((ahead_ - QUEUE) * said_ * 0.98 * 1e9) : 0; }

}  // namespace trance
