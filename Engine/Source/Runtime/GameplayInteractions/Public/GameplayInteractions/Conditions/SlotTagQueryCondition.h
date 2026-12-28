#pragma once

#include <GameplayInteractions/Conditions/InteractionCondition.h>
#include <GameplayInteractions/Conditions/SlotTagQueryConditionInstanceData.h>
#include <GameplayInteractions/InteractionSlotTagSource.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/TagQuery.h>

namespace rocks {

// 자리의 태그가 질의에 맞는지다(UE FGameplayInteractionQuerySlotTagCondition —
// Docs/Design/SmartObject 6.5절). 빈 질의는 맞지 않는다. 모양이 깨진 질의는 컴파일 Error다.
//
// 사용 예: 상대가 앉아 있고 바쁘지 않을 때만 들어간다. query는 tags::TagQueryBuilder로 만든다.
ROCKS_CLASS(DisplayName = "Slot Tag Query")
class ROCKS_GAMEPLAYINTERACTIONS_API SlotTagQueryCondition final : public InteractionCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit SlotTagQueryCondition(Allocator& allocator) noexcept
        : InteractionCondition(allocator), query(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SlotTagQueryConditionInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    InteractionSlotTagSource source = InteractionSlotTagSource::RuntimeTags;
    ROCKS_PROPERTY(Edit, Category = "Condition") tags::TagQuery query;
    // 참이면 결과를 뒤집는다. 없어진 자리는 그래도 거짓이다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks
