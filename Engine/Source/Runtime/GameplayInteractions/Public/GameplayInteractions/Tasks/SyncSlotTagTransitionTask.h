#pragma once

#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/Tag.h>

namespace rocks {

// 두 tree가 함께 다음 상태로 넘어가게 하는 task다(UE FGameplayInteractionSyncSlotTagTransitionTask
// — Docs/Design/SmartObject 6.5절). 상대 자리에 transitionFromTag가 보이면 그 자리에 eventTag를
// 보내 상대를 넘기고, 이어서 transitionToTag가 보이면 이 tree에 eventTag를 보내 스스로 넘어간다.
//
// 사용 예: 악수. 상대가 State.WaitingForHandshake면 Event.StartHandshake를 보내고, 상대가
// State.Handshaking이 되면 같은 event로 이쪽 상태도 넘어간다.
ROCKS_CLASS(DisplayName = "Sync Slot Tag Transition")
class ROCKS_GAMEPLAYINTERACTIONS_API SyncSlotTagTransitionTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit SyncSlotTagTransitionTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SyncSlotTagTransitionTaskInstanceData instance;
    // 상대가 넘어갈 준비가 된 태그다. 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag transitionFromTag;
    // 상대가 넘어간 태그다. 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag transitionToTag;
    // 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag transitionEventTag;
};

} // namespace rocks
