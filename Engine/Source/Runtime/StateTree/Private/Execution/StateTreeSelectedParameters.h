#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeInstanceValue.h>

namespace rocks {

// 상태를 고르는 동안 만든 매개변수 임시 자리 하나다(UE SelectState의 임시 instance —
// Docs/Design/StateTree 8.6절). 활성 상태 id로 가리킨다. id는 고를 때마다 새로 나오므로 후보끼리
// 섞이지 않는다.
struct StateTreeSelectedParameters {
    uint32 stateId = 0;
    // StateTreeCompactParameters 값이다(들어가기가 활성 자리로 옮겨 가면 빈 값).
    StateTreeInstanceValue value;
};

} // namespace rocks
