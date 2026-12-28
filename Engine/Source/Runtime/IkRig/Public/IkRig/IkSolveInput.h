#pragma once

#include <Core/Containers/Span.h>
#include <IkRig/IkResolvedGoal.h>

namespace rocks {

// 솔버를 한 번 돌릴 때 주는 것이다.
struct IkSolveInput {
    // IkBindContext::goals와 같은 차례다. 계산하지 않는 본의 목표는 꺼져 있어야
    // 한다(ResolveIkGoal이 그렇게 준다).
    Span<const IkResolvedGoal> goals;
    // 거짓이면 솔버의 기억을 바꾸지 않는다. 화면에 쓰지 않는 평가(예: 특정 시각의 pose를 묻는
    // 질의)에 쓴다.
    bool updatesMemory = true;
};

} // namespace rocks
