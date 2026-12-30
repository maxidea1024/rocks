#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// sight 원뿔 판정이다(UE FAISystem::CheckIsTargetInSightCone — Docs/Design/AiRuntime 9.14절).
struct ROCKS_AI_API AiSightCone {
    // start에서 coneDirection(단위 벡터)으로 연 원뿔 안에 target이 있는지다. 꼭짓점은 start에서
    // backwardOffset만큼 뒤로 민다(거의 0이면 start). 꼭짓점에서 target까지 거리²가
    // [nearClippingRadiusSq, farClippingRadiusSq] 안이고, 거의 0이면 참, 아니면 방향 내적 >
    // peripheralVisionAngleCos면 참이다.
    //
    // 사용 예:
    //   const bool inside = AiSightCone::IsTargetInSightCone(eye, forward, 0.0f, 0.0f, 0.0f,
    //                                                        3000.0f * 3000.0f, target);
    static bool IsTargetInSightCone(const Vec3d& start, const Vec3d& coneDirection,
                                    float peripheralVisionAngleCos, float backwardOffset,
                                    float nearClippingRadiusSq, float farClippingRadiusSq,
                                    const Vec3d& target) noexcept;
};

} // namespace rocks
