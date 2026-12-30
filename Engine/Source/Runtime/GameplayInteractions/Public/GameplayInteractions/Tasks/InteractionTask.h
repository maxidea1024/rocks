#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>

namespace rocks {

// 상호작용 tree에서만 쓰는 task의 기반이다(UE FGameplayInteractionStateTreeTask —
// Docs/Design/SmartObject 6.5절). 스키마가 InteractionStateTreeSchema가 아닌 tree에 놓으면 컴파일
// Error다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class WaveToPartner final : public InteractionTask { ... };
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAYINTERACTIONS_API InteractionTask : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit InteractionTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    TypeId RequiredSchema() const noexcept final;
};

} // namespace rocks
