#include "AiDebuggerCategories.h"

#include "AiDebuggerCategory.h"
#include "BehaviorTreeDebuggerCategory.h"
#include "EqsDebuggerCategory.h"
#include "PerceptionDebuggerCategory.h"
#include "PerceptionSystemDebuggerCategory.h"

namespace rocks::detail {

namespace {

// 자리와 처음 상태는 UE와 같다(AIModule.cpp:79).
constexpr int32 AiSlot = 1;
constexpr int32 BehaviorTreeSlot = 2;

GameplayDebuggerCategoryType AiType() noexcept {
    auto type = MakeGameplayDebuggerCategoryType<AiDebuggerCategory>("AI");
    type.slot = AiSlot;
    // 대상이 없어도 머리 위 표시를 그린다.
    type.needsTarget = false;
    return type;
}

GameplayDebuggerCategoryType BehaviorTreeType() noexcept {
    auto type = MakeGameplayDebuggerCategoryType<BehaviorTreeDebuggerCategory>("BehaviorTree");
    type.slot = BehaviorTreeSlot;
    type.keys = BehaviorTreeDebuggerCategory::Keys();
    return type;
}

GameplayDebuggerCategoryType EqsType() noexcept {
    auto type = MakeGameplayDebuggerCategoryType<EqsDebuggerCategory>("EQS");
    type.enabledByDefault = false;
    type.keys = EqsDebuggerCategory::Keys();
    return type;
}

GameplayDebuggerCategoryType PerceptionType() noexcept {
    auto type = MakeGameplayDebuggerCategoryType<PerceptionDebuggerCategory>("Perception");
    type.enabledByDefault = false;
    return type;
}

GameplayDebuggerCategoryType PerceptionSystemType() noexcept {
    auto type =
        MakeGameplayDebuggerCategoryType<PerceptionSystemDebuggerCategory>("PerceptionSystem");
    type.enabledByDefault = false;
    type.needsTarget = false;
    return type;
}

} // namespace

Span<const GameplayDebuggerCategoryType> AiDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {AiType(), BehaviorTreeType(), EqsType(),
                                                         PerceptionType(), PerceptionSystemType()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::detail
