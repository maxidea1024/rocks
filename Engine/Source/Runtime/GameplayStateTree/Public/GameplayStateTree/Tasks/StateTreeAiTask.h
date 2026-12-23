#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>

namespace rocks {

// AI Controller가 있어야 도는 task의 기반이다(UE FStateTreeAITaskBase —
// Docs/Design/StateTree 12.3절). StateTreeAiComponentSchema를 쓰는 tree만 받는다. Controller는 입력
// 필드로 받아 문맥 data `AiController`에 묶는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class FleeEnemy final : public StateTreeAiTask { ... };
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeAiTask : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeAiTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }
};

} // namespace rocks
