#pragma once

#include <GameplayInteractions/InteractionTriggerTiming.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/SendSlotEventTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/Tag.h>

namespace rocks {

// 자리에 event를 보내는 task다(UE FGameplayInteractionSendSlotEventTask — Docs/Design/SmartObject
// 6.5절). 그 자리를 ListenSlotEventsTask로 듣는 tree와, 객체를 구독한 게임 코드가 받는다.
//
// 사용 예: 악수를 마치고 나올 때 상대에게 알린다: timing = OnExitSucceeded, eventTag =
// Event.HandshakeDone.
ROCKS_CLASS(DisplayName = "Send Slot Event")
class ROCKS_GAMEPLAYINTERACTIONS_API SendSlotEventTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit SendSlotEventTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") SendSlotEventTaskInstanceData instance;
    // eventTag와 payload가 모두 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag eventTag;
    ROCKS_PROPERTY(Edit, Category = "Parameter") InstancedStruct<> payload;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    InteractionTriggerTiming timing = InteractionTriggerTiming::OnEnter;
    // 밖에서 멈춘 tree를 실패로 본다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool handleExternalStopAsFailure = true;
    // 같은 상태가 다시 골라졌을 때도 보낸다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool triggerOnReselect = true;
};

} // namespace rocks
