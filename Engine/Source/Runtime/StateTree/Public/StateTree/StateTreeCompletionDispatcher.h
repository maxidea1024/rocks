#pragma once

#include <StateTree/StateTreeTypes.h>

namespace rocks {

// task가 끝날 때 알릴 dispatcher 하나다(UE FTaskCompletionDispatcher — Docs/Design/StateTree
// 9.12절). 컴파일이 만들고 template이 가진다(CompletionDispatchers).
struct StateTreeCompletionDispatcher {
    // 끝나는 task의 노드 번호다.
    StateTreeIndex16 node;
    // 알리는 결과다(None이 아니다).
    StateTreeTaskCompletionCondition condition = StateTreeTaskCompletionCondition::Completes;
    StateTreeIndex16 dispatcher;
};

} // namespace rocks
