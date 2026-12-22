#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeBindingPath.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// property binding 하나다(UE FStateTreePropertyPathBinding — Docs/Design/StateTree 7.4절): 소스
// 경로의 값을 대상 경로로 복사한다. 대상 경로 첫 멤버가 BindOutput이면 출력 binding이라 실행 중
// 복사 방향이 대상 → 소스다(저장하지 않고 컴파일이 정한다 — SRD50). 대상이
// StateTreeDelegateListener면 복사가 아니라 delegate를 잇는다(9.12절).
//
// 사용 예:
//   StateTreePropertyBinding binding(allocator);
//   binding.source.structId = evaluator.id;
//   binding.target.structId = task.id;
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreePropertyBinding {
    ROCKS_GENERATED_BODY()

    explicit StateTreePropertyBinding(Allocator& allocator) noexcept
        : source(allocator), target(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Binding") StateTreeBindingPath source;
    ROCKS_PROPERTY(Edit, Category = "Binding") StateTreeBindingPath target;
    // None이 아니면 소스는 멤버가 아니라 소스 task가 그 결과로 끝남이다(UE CompletionBinding).
    // 소스 경로는 비우고 대상은 delegate listener다.
    ROCKS_PROPERTY(Edit, Category = "Binding")
    StateTreeTaskCompletionCondition completion = StateTreeTaskCompletionCondition::None;
};

} // namespace rocks
