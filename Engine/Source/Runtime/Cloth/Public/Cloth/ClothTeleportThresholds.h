#pragma once

#include <Base/Types.h>

// 컴포넌트의 teleport 판정 문턱이다(Docs/Design/ClothSimulation 13.3.4절 — UE
// USkeletalMeshComponent bResetAfterTeleport·ClothTeleportDistThresholdSquared·
// ClothTeleportCosineThresholdInRad). 거리 제곱과 cos은 ClothTeleportDistanceSquared·
// ClothTeleportCosine으로 미리 계산한 값이다.
//
// 사용 예:
//   ClothTeleportThresholds thresholds;
//   thresholds.distanceSquared = ClothTeleportDistanceSquared(300.0f);
//   thresholds.cosine = ClothTeleportCosine(0.0f);   // 1 = 회전 판정 끔
namespace rocks {

struct ClothTeleportThresholds {
    // 참이면 판정이 TeleportAndReset, 거짓이면 Teleport다.
    bool resetAfterTeleport = true;
    // 루트 본 이동 거리 제곱 문턱(cm²)이다. 0 이하면 거리 판정을 끈다.
    float distanceSquared = 0.0f;
    // 루트 본 회전 cos 문턱이다. 1 이상이면 회전 판정을 끈다.
    float cosine = 1.0f;
};

} // namespace rocks
