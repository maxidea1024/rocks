#pragma once

#include <GameplayInteractions/Conditions/InteractionCondition.h>
#include <GameplayInteractions/Conditions/SlotTagsMatchConditionInstanceData.h>
#include <GameplayInteractions/InteractionSlotTagSource.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/TagMatchType.h>

namespace rocks {

// 자리의 태그가 tagsToMatch와 맞는지다(UE FGameplayInteractionSlotTagsMatchCondition —
// Docs/Design/SmartObject 6.5절). 사전에 없는 태그는 아무 자리도 갖지 않은 것이다.
//
// 사용 예: 상대 자리가 State.Sitting일 때만 말을 건다.
ROCKS_CLASS(DisplayName = "Slot Tags Match")
class ROCKS_GAMEPLAYINTERACTIONS_API SlotTagsMatchCondition final : public InteractionCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit SlotTagsMatchCondition(Allocator& allocator) noexcept
        : InteractionCondition(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SlotTagsMatchConditionInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    InteractionSlotTagSource source = InteractionSlotTagSource::RuntimeTags;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    tags::TagMatchType matchType = tags::TagMatchType::Any;
    // 참이면 하위 태그를 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool exactMatch = false;
    // 참이면 결과를 뒤집는다. 없어진 자리는 그래도 거짓이다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks
