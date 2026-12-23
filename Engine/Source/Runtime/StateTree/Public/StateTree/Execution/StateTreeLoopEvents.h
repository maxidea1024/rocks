#pragma once

#include <Base/Types.h>

namespace rocks {

// StateTreeExecutionContext::ForEachEvent의 콜백이 돌려주는 값이다(UE EStateTreeLoopEvents).
enum class StateTreeLoopEvents : uint8 {
    // 다음 event로 간다.
    Next,
    // 순회를 끝낸다.
    Break,
    // 이 event를 대기열에서 빼고 다음으로 간다.
    Consume
};

} // namespace rocks
