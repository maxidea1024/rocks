#pragma once

#include <GameplayInteractions/Conditions/InteractionCondition.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidConditionInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 자리가 아직 있는지다(UE FGameplayInteractionIsSlotHandleValidCondition — Docs/Design/SmartObject
// 6.5절).
//
// 사용 예: FindSlotTask가 찾은 상대 자리를 다음 상태로 들어가기 전에 확인한다.
ROCKS_CLASS(DisplayName = "Is Slot Handle Valid")
class ROCKS_GAMEPLAYINTERACTIONS_API IsSlotHandleValidCondition final
    : public InteractionCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit IsSlotHandleValidCondition(Allocator& allocator) noexcept
        : InteractionCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") IsSlotHandleValidConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks
