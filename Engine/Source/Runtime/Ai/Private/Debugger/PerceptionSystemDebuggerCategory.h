#pragma once

#include <GameplayDebugger/GameplayDebuggerCategory.h>

namespace rocks::detail {

// PerceptionSystem 항목이다(Docs/Design/AiRuntime 15.6절, UE
// FGameplayDebuggerCategory_PerceptionSystem). World의 listener 수와 감각마다의 상태를 보인다.
class PerceptionSystemDebuggerCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
};

} // namespace rocks::detail
