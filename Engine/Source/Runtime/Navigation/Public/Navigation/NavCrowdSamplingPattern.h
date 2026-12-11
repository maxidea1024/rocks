#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>

namespace rocks {

// crowd 회피의 사용자 표본 패턴이다(Docs/Design/Navigation 7.4절 — UE
// FCrowdAvoidanceSamplingPattern). 표본 i는 원하는 속도 방향에서 angles[i](rad)만큼 돈 방향, 최대
// 속력 × radii[i] 거리다(Recast 공간에서 돈다 — UE와 같은 방향).
// NavCrowdAvoidanceConfig::customPatternIndex가 이 패턴 번호를 고른다. 표본은 1–16개이고 두 배열
// 길이가 같아야 한다(NavigationSettings::Validate).
//
// 사용 예:
//   NavCrowdSamplingPattern pattern(allocator);
//   (void)pattern.angles.TryPushBack(0.0f);
//   (void)pattern.radii.TryPushBack(1.0f);
ROCKS_STRUCT()
struct NavCrowdSamplingPattern {
    ROCKS_GENERATED_BODY()

    explicit NavCrowdSamplingPattern(Allocator& allocator) noexcept
        : angles(allocator), radii(allocator) {
    }

    // 표본 방향(rad)이다.
    ROCKS_PROPERTY(Edit, Category = "Pattern",
                   Help = "Sample angles in radians from the desired velocity direction.")
    Array<float> angles;
    // 표본 거리 비율(0–1)이다.
    ROCKS_PROPERTY(Edit, Category = "Pattern",
                   Help = "Sample distances as a fraction (0-1) of the maximum speed.")
    Array<float> radii;
};

} // namespace rocks
