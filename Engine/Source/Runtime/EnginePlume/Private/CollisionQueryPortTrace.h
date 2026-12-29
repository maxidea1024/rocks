#pragma once

#include <Collision/CollisionTypes.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// CollisionQueryPort 비동기 질의
// 하나다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.5절 — UE
// FNiagaraCollisionTrace). 위치는 World 좌표(cm)이고 쌓을 때 시뮬레이션 좌표에서 바꾼다(그 step의
// LWC tile).
struct CollisionQueryPortTrace {
    Vec3d start;
    Vec3d end;
    CollisionChannel channel = CollisionChannel::WorldStatic;
    bool traceComplex = false;
};

} // namespace rocks
