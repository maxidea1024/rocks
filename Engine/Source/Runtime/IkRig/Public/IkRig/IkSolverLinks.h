#pragma once

#include <Core/Containers/Span.h>
#include <IkRig/IkSolverLink.h>
#include <IkRig/IkSolverReach.h>

namespace rocks {

// 솔버 정의가 본과 목표를 적는 칸 모두다(Docs/Design/IkRig 6.2절). 편집기와 도구가 솔버의 종류를
// 모르고도 목표를 잇고, 이름을 바꾸고, 본을 정한다. Goal은 여럿일 수 있고 나머지는 하나까지다.
struct IkSolverLinks {
    Span<const IkSolverLink> fields{};
    IkSolverReach reach = IkSolverReach::BelowStart;
};

} // namespace rocks
