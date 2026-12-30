#pragma once

#include <Base/Types.h>

namespace rocks {

// crowd가 agent를 어떻게 다루는지다(Docs/Design/Navigation 7.3절 — UE ECrowdSimulationState).
// crowd에서 빼려면(UE Disabled) 등록하지 않는다.
enum class NavCrowdSimulation : uint8 {
    // 경로 따라가기·회피를 계산하고 속도를 돌려준다.
    Enabled,
    // 다른 agent가 피할 장애물로만 있다(위치·속도만 읽고 계산·갱신 표지 없음).
    ObstacleOnly
};

} // namespace rocks
