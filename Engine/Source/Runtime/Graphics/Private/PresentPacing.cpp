#include <Graphics/PresentPacing.h>

#include <Platform/PlatformMath.h>

namespace rocks::graphics {

namespace {

// 표준편차를 빼는 비율이다(FidelityFX varianceFactor의 기본값).
constexpr double DeviationWeight = 0.1;

} // namespace

uint64 PresentPacing::NextInterval(uint64 readyTime, bool hasGenerated) noexcept {
    interval_ = Measure(readyTime, hasGenerated);
    return interval_;
}

uint64 PresentPacing::TargetTime() const noexcept {
    return interval_ != 0 ? previousPresent_ + interval_ : 0;
}

void PresentPacing::Presented(uint64 startTime) noexcept {
    previousPresent_ = startTime;
}

uint64 PresentPacing::Measure(uint64 readyTime, bool hasGenerated) noexcept {
    const bool measured = hasPrevious_;
    const uint64 interval = readyTime > previousTime_ ? readyTime - previousTime_ : 0;
    previousTime_ = readyTime;
    hasPrevious_ = true;
    if (!hasGenerated || (measured && interval > LongestInterval)) {
        next_ = 0;
        count_ = 0;
        return 0;
    }

    if (measured) {
        samples_[next_] = static_cast<double>(interval);
        next_ = (next_ + 1) % SampleCount;
        count_ = count_ < SampleCount ? count_ + 1 : SampleCount;
    }

    if (count_ < SampleCount) {
        return 0;
    }

    double average = 0.0;
    for (const double sample : samples_) {
        average += sample;
    }

    average /= static_cast<double>(SampleCount);
    double variance = 0.0;
    for (const double sample : samples_) {
        variance += (sample - average) * (sample - average);
    }

    variance /= static_cast<double>(SampleCount);
    const double target = average * 0.5 - platform::PlatformMath::Sqrt(variance) * DeviationWeight -
                          static_cast<double>(SafetyMargin);
    return target > 0.0 ? static_cast<uint64>(target) : 0;
}

void PresentPacing::Reset() noexcept {
    next_ = 0;
    count_ = 0;
    previousTime_ = 0;
    hasPrevious_ = false;
    interval_ = 0;
    previousPresent_ = 0;
}

} // namespace rocks::graphics
