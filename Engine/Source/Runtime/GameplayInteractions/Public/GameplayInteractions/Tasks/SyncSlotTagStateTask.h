#pragma once

#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/Tag.h>

namespace rocks {

// 자리의 태그가 있는 동안 두 tree를 같은 상태에 두는 task다(UE
// FGameplayInteractionSyncSlotTagStateTask — Docs/Design/SmartObject 6.5절). tagToMonitor가
// 없어지거나 이 task가 나가면, 자리와 이 tree 양쪽에 breakEventTag를 한 번 보낸다. 한쪽이 떠나면
// 다른 쪽도 나가게 할 때 쓴다.
//
// 사용 예: 대화하는 둘이 서로의 자리를 지켜본다: tagToMonitor = State.Talking, breakEventTag =
// Event.StopTalking.
ROCKS_CLASS(DisplayName = "Sync Slot Tag State")
class ROCKS_GAMEPLAYINTERACTIONS_API SyncSlotTagStateTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit SyncSlotTagStateTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SyncSlotTagStateTaskInstanceData instance;
    // 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag tagToMonitor;
    // 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag breakEventTag;
};

} // namespace rocks
