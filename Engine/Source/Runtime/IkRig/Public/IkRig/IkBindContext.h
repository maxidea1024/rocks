#pragma once

#include <Core/Containers/Span.h>
#include <IkRig/IkGoalBone.h>
#include <IkRig/IkHierarchy.h>

namespace rocks {

// 솔버를 메시에 연결할 때 보는 것이다. goals의 차례가 Solve에 주는 목표의 차례다. 본을 찾지 못한
// 목표는 goals에 넣지 않는다.
struct IkBindContext {
    const IkHierarchy& hierarchy;
    Span<const IkGoalBone> goals;
};

} // namespace rocks
