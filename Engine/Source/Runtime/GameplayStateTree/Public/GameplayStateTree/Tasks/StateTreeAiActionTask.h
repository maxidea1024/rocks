#pragma once

#include <GameplayStateTree/Tasks/StateTreeAiTask.h>

namespace rocks {

// AI Controller로 몸을 움직이는 task의 기반이다(UE FStateTreeAIActionTaskBase —
// Docs/Design/StateTree 12.8절). StateTreeAiTask와 하는 일은 같고 편집기에서 행동 묶음으로
// 모인다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class JumpOverWall final : public StateTreeAiActionTask { ... };
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeAiActionTask : public StateTreeAiTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeAiActionTask(Allocator& allocator) noexcept : StateTreeAiTask(allocator) {
    }
};

} // namespace rocks
