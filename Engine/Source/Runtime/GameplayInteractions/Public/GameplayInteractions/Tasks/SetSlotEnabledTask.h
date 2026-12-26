#pragma once

#include <GameplayInteractions/InteractionModifyTiming.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 자리를 켜거나 끄는 task다(UE FGameplayInteractionSetSlotEnabledTask — Docs/Design/SmartObject
// 6.5절). 되돌릴 때는 들어갈 때의 값으로 둔다. 이미 한 예약은 끊지 않는다.
//
// 사용 예: 문을 지나는 동안 반대쪽 자리를 끈다: targetSlot에 반대쪽 자리를 묶고 enableSlot = false.
ROCKS_CLASS(DisplayName = "Set Slot Enabled")
class ROCKS_GAMEPLAYINTERACTIONS_API SetSlotEnabledTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit SetSlotEnabledTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SetSlotEnabledTaskInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    InteractionModifyTiming timing = InteractionModifyTiming::OnEnterUndoOnExit;
    // 밖에서 멈춘 tree를 실패로 본다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool handleExternalStopAsFailure = true;
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool enableSlot = true;
};

} // namespace rocks
