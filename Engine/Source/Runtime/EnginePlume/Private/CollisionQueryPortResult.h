#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// CollisionQueryPort 질의 결과
// 하나다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.5·9.22.6절 — UE
// FNiagaraDICollsionQueryResult). hit가 거짓이면 다른 칸은 모두 0이다.
// - position: 막는 hit의 World 위치(cm — 읽을 때 그 step의 LWC tile 상대로 바꾼다).
// - normal: 맞은 표면의 바깥 법선이다.
// - friction·restitution: 맞은 재질의 마찰·반발 계수다(HitResult::friction·restitution).
// - surfaceIndex: 맞은 재질의 표면 종류다(HitResult::surfaceType — UE PhysicalSurface 번호).
struct CollisionQueryPortResult {
    bool hit = false;
    bool insideMesh = false;
    Vec3d position;
    Vec3 normal;
    float friction = 0.0f;
    float restitution = 0.0f;
    int32 surfaceIndex = 0;
};

} // namespace rocks
