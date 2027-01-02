#pragma once

#include <Base/Types.h>

namespace rocks {

// 솔버 정의의 칸이 가리키는 것이다(Docs/Design/IkRig 6.2절).
enum class IkSolverLinkKind : uint8 {
    // 시작 본이다.
    StartBone,
    // 사용자가 고르는 끝 본이다.
    EndBone,
    // 목표 하나다.
    Goal,
    // 목표마다 한 줄인 목록이다. 줄에 goal 칸이 있다.
    Goals,
    // 본마다 한 줄인 목록이다. 줄에 bone 칸이 있다.
    Bones,
};

} // namespace rocks
