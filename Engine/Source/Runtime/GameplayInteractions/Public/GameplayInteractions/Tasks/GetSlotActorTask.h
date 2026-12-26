#pragma once

#include <GameplayInteractions/Tasks/GetSlotActorTaskInstanceData.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 자리에서 상호작용하는 Actor를 찾는 task다(UE FGameplayInteractionGetSlotActorTask —
// Docs/Design/SmartObject 6.5절). 예약만 하고 아직 시작하지 않은 사용자는 찾지 못한다.
//
// 사용 예: 상대 자리를 FindSlotTask로 찾고, 그 자리의 Actor를 바라본다.
ROCKS_CLASS(DisplayName = "Get Slot Actor")
class ROCKS_GAMEPLAYINTERACTIONS_API GetSlotActorTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit GetSlotActorTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") GetSlotActorTaskInstanceData instance;
    // Actor가 없으면 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool failIfNotFound = true;
};

} // namespace rocks
