#include "OneEuroFilter.h"

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 한 프레임으로 보는 시간의 범위다(초). 멈칫한 프레임에서 속도가 튀지 않게 한다.
constexpr double ShortestFilterFrame = 1.0 / 240.0;
constexpr double LongestFilterFrame = 1.0 / 15.0;

double LowPass(double before, double value, double frequency, double deltaSeconds) noexcept {
    const double weight = math::TwoPi<double> * frequency * deltaSeconds;
    return before + (value - before) * (weight / (1.0 + weight));
}

} // namespace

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

    const double step = math::Clamp(deltaSeconds, ShortestFilterFrame, LongestFilterFrame);
    // 이 프레임률로 볼 수 있는 가장 빠른 진동수다(나이퀴스트).
    const double highest = 0.5 / step;
    speed_ = LowPass(speed_, (value - raw_) / step,
                     math::Min(settings.velocityCutoffFrequency, highest), step);
    raw_ = value;
    const double cutoff =
        math::Min(settings.cutoffFrequency, highest) + settings.responsiveness * math::Abs(speed_);
    filtered_ = LowPass(filtered_, value, cutoff, step);
    return filtered_;
}

} // namespace rocks
