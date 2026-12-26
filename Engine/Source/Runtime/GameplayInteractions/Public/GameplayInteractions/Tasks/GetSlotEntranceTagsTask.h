#pragma once

#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTaskInstanceData.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 입구에 적힌 태그를 읽는 task다(UE FStateTreeTask_GetSlotEntranceTags — Docs/Design/SmartObject
// 6.5절). 입구가 없거나 객체가 없어졌으면 실패다.
//
// 사용 예: entrance를 문맥 data `SlotEntranceHandle`에 묶고, 어느 쪽에서 들어왔는지로 앉는 동작을
// 고른다.
ROCKS_CLASS(DisplayName = "Get Slot Entrance Tags")
class ROCKS_GAMEPLAYINTERACTIONS_API GetSlotEntranceTagsTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit GetSlotEntranceTagsTask(Allocator& allocator) noexcept
        : InteractionTask(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") GetSlotEntranceTagsTaskInstanceData instance;
};

} // namespace rocks
