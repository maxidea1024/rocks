#pragma once

#include <Base/Types.h>

namespace rocks {

// crowd가 agent에 켜는 계산이다(Docs/Design/Navigation 7.3절 — UE UCrowdFollowingComponent 표지,
// Detour DT_CROWD_* 값과 따로 두고 crowd 구현이 옮긴다). 경로 띄우기는 늘 켜져 있어 표지가
// 없다(UE도 DT_CROWD_OFFSET_PATH를 읽지 않는다).
enum class NavCrowdUpdateFlags : uint8 {
    None = 0,
    // 모퉁이 앞에서 미리 꺾는다.
    AnticipateTurns = 1u << 0,
    // 다른 agent·벽을 속도 표본으로 피한다.
    ObstacleAvoidance = 1u << 1,
    // 가까운 agent와 거리를 벌린다.
    Separation = 1u << 2,
    // 보이는 곳까지 통로를 줄인다(Detour VIS와 VIS_MULTI를 함께 켠다).
    OptimizeVisibility = 1u << 3,
    // 통로 위상을 짧은 검색으로 다듬는다.
    OptimizeTopology = 1u << 4,
    // 목표 가까이에서 줄어든 속력으로 닿는다.
    SlowdownAtGoal = 1u << 5
};

constexpr NavCrowdUpdateFlags operator|(NavCrowdUpdateFlags left,
                                        NavCrowdUpdateFlags right) noexcept {
    return static_cast<NavCrowdUpdateFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

// flags에 flag가 있으면 참이다.
constexpr bool HasNavCrowdUpdateFlag(NavCrowdUpdateFlags flags, NavCrowdUpdateFlags flag) noexcept {
    return (static_cast<uint8>(flags) & static_cast<uint8>(flag)) != 0;
}

} // namespace rocks
