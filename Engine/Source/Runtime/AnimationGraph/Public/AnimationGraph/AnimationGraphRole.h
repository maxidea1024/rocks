#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드가 가진 하위 그래프의 역할이다(Docs/Design/AnimationGraph 16.3절). 문서의
// Graph::domainRole에 적는 번호라 바꾸지 않는다. 주 그래프는 0이다.
enum class AnimationGraphRole : uint32 {
    Main = 0,
    // 상태 기계의 상태와 전이가 있다.
    StateMachine = 1,
    // 상태의 자세를 만든다.
    State = 2,
    // 전이나 분기점의 조건을 계산한다.
    Condition = 3,
    // 전이하는 동안 두 상태의 자세를 섞는다.
    Transition = 4
};

} // namespace rocks
