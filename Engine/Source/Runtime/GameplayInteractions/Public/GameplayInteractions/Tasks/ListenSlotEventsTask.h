#pragma once

#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 자리에 온 event를 이 tree의 event로 넘기는 task다(UE FGameplayInteractionListenSlotEventsTask —
// Docs/Design/SmartObject 6.5절). 태그와 payload를 그대로 넘기므로, 상태의 OnEvent 전환이 받는다.
//
// 사용 예: targetSlot을 내 자리에 묶어 상대가 SendSlotEventTask로 보낸 event를 받는다.
ROCKS_CLASS(DisplayName = "Listen Slot Events")
class ROCKS_GAMEPLAYINTERACTIONS_API ListenSlotEventsTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit ListenSlotEventsTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") ListenSlotEventsTaskInstanceData instance;
};

} // namespace rocks
