#pragma once

#include <Base/Types.h>

namespace rocks {

// 솔버가 움직이는 본의 범위다(Docs/Design/IkRig 6.2절). 편집기가 그 본을 강조한다.
enum class IkSolverReach : uint8 {
    // 시작 본과 그 아래 모두다. 시작 본의 칸이 없으면 목표의 본과 그 아래다.
    BelowStart,
    // 시작 본에서 목표의 본까지 가는 길이다.
    StartToGoals,
};

} // namespace rocks
