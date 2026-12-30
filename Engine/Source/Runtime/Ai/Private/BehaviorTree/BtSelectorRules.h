#pragma once

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

// 표준 노드의 선택자 도우미다(Docs/Design/AiRuntime 8.17절). decorator·task 실행 노드 파일들이 같이
// 쓴다.
namespace rocks::bt_selector {

// 선택자를 풀되 이름이 None이면 SelfActor key로 푼다(UE 생성자의 SelectedKeyName =
// FBlackboard::KeySelf — Rocks 에셋 생성자는 Name pool이 없다, 8.17절). 오류: Name pool이 없으면
// NotReady, 이름·선택자 할당 실패.
inline Result<void> ResolveSelectorOrSelf(BtBuildContext& context,
                                          const BlackboardKeySelector& selector,
                                          BlackboardKeySelector& resolved) noexcept {
    if (!selector.selectedKeyName.IsNone()) {
        return context.ResolveKeySelector(selector, resolved);
    }

    BlackboardKeySelector self(context.NodeAllocator());
    if (auto copied = self.TryCopyFrom(selector); !copied) {
        return copied;
    }

    NamePool* names = context.Assets().Names();
    auto name = names != nullptr ? names->TryIntern(BlackboardData::SelfKeyName)
                                 : Result<Name>::Failure(ErrorCode::NotReady);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    self.selectedKeyName = name.Value();
    return context.ResolveKeySelector(self, resolved);
}

} // namespace rocks::bt_selector
