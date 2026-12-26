#pragma once

#include <GameplayInteractions/InteractionSlotLookup.h>
#include <GameplayInteractions/Tasks/FindSlotTaskInstanceData.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/Tag.h>

namespace rocks {

// 같은 객체의 다른 자리를 찾는 task다(UE FGameplayInteractionFindSlotTask — Docs/Design/SmartObject
// 6.5절). 들어갈 때 한 번 찾고, 못 찾으면 실패다. 찾으면 상태가 끝날 때까지 돈다.
//
// 사용 예: 대화 자리에서 상대의 자리를 찾는다. referenceSlot을 문맥 data
// `SmartObjectClaimedHandle`의 slot에 묶고, lookup = LinkTag, tag = Slot.Partner로 둔다.
ROCKS_CLASS(DisplayName = "Find Slot")
class ROCKS_GAMEPLAYINTERACTIONS_API FindSlotTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit FindSlotTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") FindSlotTaskInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    InteractionSlotLookup lookup = InteractionSlotLookup::LinkTag;
    // 이 태그이거나 그 하위 태그면 맞는다.
    // 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag tag;
};

} // namespace rocks
