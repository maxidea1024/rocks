#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// template 하나의 노드들이 쓰는 실행 runtime data다(UE FStateTreeInstanceStorage의
// ExecutionRuntimeData — Docs/Design/StateTree 10.8·10.10절). 그 template의 실행 tree가 없어져도
// 실행이 끝날 때까지 남고, 같은 template을 다시 부르면 이어 쓴다.
struct StateTreeTemplateRuntime {
    StateTreeTemplateRuntime(SharedPtr<const StateTreeTemplate> source,
                             Allocator& allocator) noexcept
        : templ(Move(source)), values(allocator) {
    }

    SharedPtr<const StateTreeTemplate> templ;
    // 번호 = StateTreeRuntimeNode::ExecutionRuntimeIndex다.
    Array<StateTreeInstanceValue> values;
};

} // namespace rocks
