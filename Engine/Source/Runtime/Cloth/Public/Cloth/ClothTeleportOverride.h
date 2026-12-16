#pragma once

#include <Base/Types.h>

// teleport 판정 CVar 덮어쓰기 값이다(Docs/Design/ClothSimulation 4.5절·13.3.4절 — UE
// p.Cloth.TeleportOverride·ResetAfterTeleport·TeleportDistanceThreshold·TeleportRotationThreshold).
// enabled면 컴포넌트 문턱 대신 이 값을 쓴다.
//
// 사용 예:
//   ClothTeleportOverride cvars;
//   cvars.enabled = true;
//   cvars.distance = 50.0f;
namespace rocks {

struct ClothTeleportOverride {
    // 컴포넌트 문턱 대신 이 값을 쓰는가다.
    bool enabled = false;
    bool resetAfterTeleport = true;
    // 이동 거리 문턱(cm)이다. 0 이하면 거리 판정을 끈다.
    float distance = 300.0f;
    // 회전 문턱(도)이다. UE처럼 > 0 검사 없이 cos을 쓴다(0이면 cos 1 — 판정 끔, 음수도 켠다).
    float rotationDegrees = 0.0f;
};

} // namespace rocks
