#pragma once

#include <Cloth/ClothTeleportMode.h>
#include <Core/Math/MathUtility.h>

// 천 문맥의 hitch 처리다(Docs/Design/ClothSimulation 4.3절·13.3.6절 4 — UE FillDeltaSeconds·
// FillTeleportMode). 컴포넌트 문맥 채우기가 쓰고 시험이 바로 부른다.
//
// 사용 예:
//   const ClothTeleportMode mode = ClothHitchTeleportMode(componentMode, delta, maxDelta, 1.5f);
//   const float inertia = ClothHitchVelocityScale(mode, 1.0f, 1.0f, delta, maxDelta);
namespace rocks {

// 문맥 teleport 모드다: 컴포넌트 모드가 Teleport보다 약하고(UE `<` 비교) 자르기 전 delta >
// maxDelta × multiplier면 Teleport, 아니면 컴포넌트 모드다.
inline ClothTeleportMode ClothHitchTeleportMode(ClothTeleportMode mode, float delta, float maxDelta,
                                                float multiplier) noexcept {
    return mode < ClothTeleportMode::Teleport && delta > maxDelta * multiplier
               ? ClothTeleportMode::Teleport
               : mode;
}

// 문맥 관성 비율이다: 모드 None ∧ 자르기 전 delta > 0이면 clamp(velocityScale, 0, clamp(maxScale,
// 0, 1)) × min(delta, maxDelta) / delta(UE와 같은 float 연산 순서), 아니면 0이다.
inline float ClothHitchVelocityScale(ClothTeleportMode mode, float velocityScale, float maxScale,
                                     float delta, float maxDelta) noexcept {
    if (mode != ClothTeleportMode::None || !(delta > 0.0f)) {
        return 0.0f;
    }

    const float limit = math::Clamp(maxScale, 0.0f, 1.0f);
    return math::Clamp(velocityScale, 0.0f, limit) * math::Min(delta, maxDelta) / delta;
}

} // namespace rocks
