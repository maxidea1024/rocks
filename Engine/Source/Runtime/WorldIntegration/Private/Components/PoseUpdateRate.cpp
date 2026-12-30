#include "PoseUpdateRate.h"

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 어느 시점에도 들지 않은 지 이만큼 지나면 화면에 없는 것으로 본다(UE bRecentlyRendered).
constexpr double UnseenSeconds = 1.0;

bool IsPoseInterval(int32 interval) noexcept {
    return interval >= 1 && interval <= PoseUpdateRateParameters::MaxInterval;
}

} // namespace

bool PoseUpdateRateParameters::IsValid() const noexcept {
    if (screenSizeCount > MaxScreenSizes || lodIntervalCount == 0 ||
        lodIntervalCount > MaxLodIntervals || !IsPoseInterval(offScreenInterval) ||
        !IsPoseInterval(maxInterpolatedInterval)) {
        return false;
    }

    for (uint32 index = 0; index < screenSizeCount; ++index) {
        const float size = screenSizes[index];
        if (!math::IsFinite(size) || size < 0.0f || (index > 0 && size > screenSizes[index - 1])) {
            return false;
        }
    }

    for (uint32 lod = 0; lod < lodIntervalCount; ++lod) {
        if (!IsPoseInterval(lodIntervals[lod])) {
            return false;
        }
    }

    return true;
}

PoseUpdateStep PoseUpdateRate::Advance(double deltaSeconds, const View& view, uint32 offset,
                                       const Overrides& overrides) noexcept {
    ++ticks_;
    ++ticksSincePose_;
    unseenSeconds_ = view.isSeen ? 0.0 : unseenSeconds_ + deltaSeconds;
    if (view.isSeen) {
        screenSize_ = view.screenSize;
    }

    if (view.isDrawn && !wasDrawn_) {
        // 숨어 있던 동안에는 화면 크기를 듣지 못했다. 보인 Tick부터 다시 센다.
        unseenSeconds_ = 0.0;
    }

    wasDrawn_ = view.isDrawn;

    const bool isOnScreen = view.isDrawn && (!view.isMeasured || unseenSeconds_ <= UnseenSeconds);
    const bool isBack = isOnScreen && !wasOnScreen_;
    wasOnScreen_ = isOnScreen;
    interval_ = isOnScreen ? VisibleInterval(view, overrides) : parameters.offScreenInterval;
    interpolates_ =
        isOnScreen && interval_ > 1 && overrides.interpolates &&
        (interval_ <= parameters.maxInterpolatedInterval || overrides.forcesInterpolation);

    const int32 phase = static_cast<int32>((ticks_ + offset) % static_cast<uint32>(interval_));
    PoseUpdateStep step;
    // 간격이 바뀌는 동안에도 지금 간격보다 오래 기다리지 않는다.
    step.evaluatesPose = isBack || phase == 0 || ticksSincePose_ >= interval_;
    if (step.evaluatesPose) {
        ticksSincePose_ = 0;
    }

    if (isBack) {
        // 오래된 pose에서 옮겨 가지 않는다.
        step.mode = PoseUpdateMode::Hold;
    } else if (interpolates_) {
        step.mode = PoseUpdateMode::Interpolate;
        step.blend = 1.0f / static_cast<float>(interval_ - phase);
    } else if (interval_ > 1) {
        step.mode = PoseUpdateMode::Hold;
    }

    return step;
}

int32 PoseUpdateRate::VisibleInterval(const View& view, const Overrides& overrides) const noexcept {
    if (!view.isMeasured || view.isPlayerControlled) {
        return 1;
    }

    if (overrides.forcedInterval > 0) {
        return overrides.forcedInterval;
    }

    if (parameters.usesLodIntervals) {
        const int32 last = static_cast<int32>(parameters.lodIntervalCount) - 1;
        return parameters.lodIntervals[math::Clamp(view.lod, 0, last)];
    }

    uint32 index = 0;
    while (index < parameters.screenSizeCount && screenSize_ <= parameters.screenSizes[index]) {
        ++index;
    }

    return static_cast<int32>(index) + 1;
}

} // namespace rocks
