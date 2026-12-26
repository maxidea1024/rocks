#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks::detail {

// BehaviorTree 항목이다(Docs/Design/AiRuntime 15.4절, UE FGameplayDebuggerCategory_BehaviorTree).
// 왼쪽 단은 brain의 판단, 오른쪽 단은 blackboard다.
class BehaviorTreeDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit BehaviorTreeDebuggerCategory(Allocator& allocator) noexcept;

    // blackboard를 올리고 내리는 키다.
    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;
    void OnTargetChanged() noexcept override;

private:
    void AddBlackboard(GameplayDebuggerReport& out) noexcept;

    // 매 프레임 다시 쓰는 자리다.
    String text_;
    // 위로 넘어간 blackboard key의 수다.
    usize scroll_ = 0;
};

} // namespace rocks::detail
