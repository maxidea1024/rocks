#include "OneEuroFilter.h"
#include "OneEuroMath.h"

#include <Core/Math/MathUtility.h>

namespace rocks {

double OneEuroFilter::Update(double value, double deltaSeconds,
                             const OneEuroSettings& settings) noexcept {
    if (deltaSeconds <= 0.0) {
        return isStarted_ ? filtered_ : value;
    }

    if (!isStarted_) {
        isStarted_ = true;
        filtered_ = value;
        raw_ = value;
        return value;
    }

    const double frame = one_euro::FrameOf(deltaSeconds);
    speed_ += ((value - raw_) / frame - speed_) *
              one_euro::LowPassWeight(
                  one_euro::LimitFrequency(settings.velocityCutoffFrequency, frame), frame);
    raw_ = value;
    const double cutoff = one_euro::LimitFrequency(settings.cutoffFrequency, frame) +
                          settings.responsiveness * math::Abs(speed_);
    filtered_ += (value - filtered_) * one_euro::LowPassWeight(cutoff, frame);
    return filtered_;
}

} // namespace rocks
