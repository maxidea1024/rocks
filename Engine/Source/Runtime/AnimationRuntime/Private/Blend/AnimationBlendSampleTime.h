#pragma once

#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationRuntime/AnimationClipData.h>
#include <AnimationRuntime/Blend/AnimationBlendPositionMove.h>
#include <Core/Math/MathUtility.h>

// 애니메이션 블렌드 표본의 시간 계산이다(Docs/Design/AnimationBlend 6.1절).
namespace rocks::animation_blend_detail {

// 표본의 배율이다. 아주 작은 두 배율의 곱이 0이 되지 않게 double로 곱한다.
inline double RateScaleOf(const AnimationBlendSample& sample,
                          const AnimationClipData& clip) noexcept {
    return static_cast<double>(clip.rateScale) * static_cast<double>(sample.rateScale);
}

inline bool IsMovingSample(const AnimationBlendSample& sample,
                           const AnimationClipData& clip) noexcept {
    return !sample.useSingleFrame && clip.playLength > 0.0f;
}

// 재생 위치에 놓인 움직이는 표본의 클립 시간이다. 배율이 음수면 끝에서 처음으로 간다.
inline double ClipSeconds(const AnimationBlendSample& sample, const AnimationClipData& clip,
                          double position) noexcept {
    const double ratio = RateScaleOf(sample, clip) < 0.0 ? 1.0 - position : position;
    return ratio * static_cast<double>(clip.playLength);
}

// 0에서 length 사이로 되돌린 값과 그때 넘어간 바퀴 수다.
struct WrappedValue {
    double value = 0.0;
    double laps = 0.0;
};

// 반복이면 value를 0에서 length로 감고, 아니면 자른다. 끝에 딱 닿은 값은 넘어가지 않고 끝에 남는다.
inline WrappedValue WrapToLength(double value, double length, bool loop) noexcept {
    if (value >= 0.0 && value <= length) {
        return {value, 0.0};
    }

    if (!loop) {
        return {math::Clamp(value, 0.0, length), 0.0};
    }

    const double laps = math::Floor(value / length);
    return {math::Clamp(value - laps * length, 0.0, length), laps};
}

// 기록에 남길 바퀴 수다. 상한에서 자른다.
inline int32 CountedLoops(double laps) noexcept {
    constexpr double MaxLoops = static_cast<double>(AnimationBlendMaxLoops);
    return static_cast<int32>(math::Clamp(laps, -MaxLoops, MaxLoops));
}

// 한 번에 가는 거리를 자른다. 시간과 배율이 아주 크면 곱이 유한하지 않을 수 있다.
inline double ClampDistance(double distance, double length) noexcept {
    constexpr double MaxLaps = 1.0e15;
    return math::Clamp(distance, -MaxLaps * length, MaxLaps * length);
}

} // namespace rocks::animation_blend_detail
