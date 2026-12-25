#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Meta/Annotations.h>

namespace rocks {

// 슬롯 트랙 위에 놓인 클립 하나다(UE FAnimSegment — Docs/Design/AnimationComposition 4.1절).
// 타임라인 위 시작 시간은 저장하지 않는다. 같은 트랙의 앞 세그먼트 길이를 더한 값이다(4.2절).
ROCKS_STRUCT()
struct AnimationCompositionSegment {
    ROCKS_GENERATED_BODY()

    // AnimationComposition::clips의 번호다(AddAnimationCompositionClip이 돌려준다).
    ROCKS_PROPERTY() uint32 clip = 0;
    // 클립에서 쓰는 범위(클립 시간 기준 초)다. 0 ≤ 시작 < 끝 ≤ 클립 길이.
    ROCKS_PROPERTY() float clipStartTime = 0.0f;
    ROCKS_PROPERTY() float clipEndTime = 0.0f;
    // 클립의 rateScale에 곱하는 배율이다(유한, 0이 아님). 음수면 거꾸로 재생한다.
    ROCKS_PROPERTY() float playRate = 1.0f;
    // 범위를 반복하는 횟수다(1 이상).
    ROCKS_PROPERTY() uint32 loopCount = 1;
};

// segment가 타임라인에서 차지하는 길이(초)다(4.2절). clipRateScale은 그 클립의
// AnimationClip::rateScale이다. 두 배율을 곱한 값은 0이 아니어야 한다(검증이 보장한다).
inline double AnimationCompositionSegmentLength(const AnimationCompositionSegment& segment,
                                                float clipRateScale) noexcept {
    const double range =
        static_cast<double>(segment.clipEndTime) - static_cast<double>(segment.clipStartTime);
    const double rate = static_cast<double>(clipRateScale) * static_cast<double>(segment.playRate);
    return static_cast<double>(segment.loopCount) * range / math::Abs(rate);
}

} // namespace rocks
