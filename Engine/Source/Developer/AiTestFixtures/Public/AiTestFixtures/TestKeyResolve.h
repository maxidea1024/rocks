#pragma once

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Result.h>

namespace rocks::ai_fixture {

// 시험 노드의 key 선택자를 트리 blackboard로 푼 번호다(UE InitializeFromAsset — 이름이 없거나
// blackboard가 없으면 무효 번호). 오류: 할당 실패.
inline Result<BlackboardKey> ResolveTestKey(const BlackboardKeySelector& selector,
                                            BtBuildContext& context) noexcept {
    if (selector.selectedKeyName.IsNone() || context.Blackboard() == nullptr) {
        return Result<BlackboardKey>::Success(InvalidBlackboardKey);
    }

    BlackboardKeySelector resolved(context.NodeAllocator());
    auto copied = resolved.TryCopyFrom(selector);
    if (!copied) {
        return Result<BlackboardKey>::Failure(copied.Error());
    }

    (void)resolved.ResolveSelectedKey(*context.Blackboard(), context.Types());
    return Result<BlackboardKey>::Success(resolved.SelectedKeyId());
}

} // namespace rocks::ai_fixture
