#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <StateTree/Execution/StateTreeTemplateRuntime.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행 tree다: 지금 도는 에셋 하나의 몫이다(UE FStateTreeExecutionFrame의 전역 칸 — Docs/Design/
// StateTree 10.10절 SRD86). 첫 tree는 Start가, 그 밖의 tree는 LinkedAsset 상태의 선택이 만든다.
// 상태·노드·자리의 번호는 tree 안에서만 뜻이 있다. frame은 자기 tree의 id를 가진다.
struct StateTreeInstanceTree {
    StateTreeInstanceTree(uint32 treeId, SharedPtr<const StateTreeTemplate> source,
                          StateTreeTemplateRuntime& templateRuntime, Allocator& allocator) noexcept
        : id(treeId), templ(Move(source)), runtime(&templateRuntime), globals(allocator) {
    }

    // 실행 안에서 겹치지 않는 번호다(0은 없음).
    uint32 id;
    SharedPtr<const StateTreeTemplate> templ;
    // 같은 template의 tree가 함께 쓴다.
    StateTreeTemplateRuntime* runtime;
    // 이 tree를 부른 LinkedAsset 상태의 실행 id다(첫 tree는 0). 그 상태의 매개변수가 이 tree의 전역
    // 매개변수다.
    uint32 callerStateId = 0;
    // 그 상태가 속한 tree다(첫 tree는 0). 이 tree보다 오래 산다.
    uint32 callerTreeId = 0;
    // 전역 노드의 instance 자리다.
    Array<StateTreeInstanceValue> globals;
    // 전역 task의 완료 칸 두 버퍼다(4.4절).
    uint32 firstCompletionBits = 0;
    uint32 secondCompletionBits = 0;
    // 들어가기를 부른 마지막 전역 노드 번호다(evaluator → 전역 task 순 — 4.10절 2).
    StateTreeIndex16 activeNodeIndex;
    // 전역 노드가 시작됐다(UE bHaveEntered).
    bool haveEntered = false;
};

} // namespace rocks
