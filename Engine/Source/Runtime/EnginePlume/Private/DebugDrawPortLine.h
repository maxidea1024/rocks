#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// DebugDrawPort가 tick 동안 모으는 선 하나다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.5절 — UE FNiagaraSimulationDebugDrawData::FGpuLine). 위치는
// 시뮬레이션 좌표(인스턴스 tile 기준)이고, 색은 UE 묶음(R<<24 | G<<16 | B<<8 | A — 성분마다 선형
// 값을 [0, 1]로 clamp해 255를 곱한 8비트)이다.
struct DebugDrawPortLine {
    Vec3 start;
    Vec3 end;
    uint32 color = 0;
};

} // namespace rocks
