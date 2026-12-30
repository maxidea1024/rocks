#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtMemoryBlock.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

class BehaviorTreeTemplate;
class BehaviorTreeTemplateSet;

// 실행 instance 기록이다(UE FBehaviorTreeInstanceId — Docs/Design/AiRuntime 4.2절·4.7절). 같은
// template을 같은 경로(뿌리부터 하위 트리 task 실행 순번)로 다시 들어가면 같은 기록을 쓴다.
// persistent memory는 탐색 되돌림 사본과 하위 트리 보관(6.2절)이다.
struct BtInstanceId {
    explicit BtInstanceId(Allocator& allocator) noexcept : path(allocator) {
    }

    BtInstanceId(BtInstanceId&&) noexcept = default;
    BtInstanceId& operator=(BtInstanceId&&) noexcept = default;

    const BehaviorTreeTemplate* tree = nullptr;
    // tree를 가진 묶음이다(AID27 — 동적 하위 트리 묶음도 이 기록이 남은 동안 산다).
    SharedPtr<const BehaviorTreeTemplateSet> templates;
    // 뿌리부터의 실행 순번 경로다(뿌리 instance는 [InvalidBtExecutionIndex]).
    Array<BtExecutionIndex> path;
    BtMemoryBlock persistentMemory;
};

} // namespace rocks
