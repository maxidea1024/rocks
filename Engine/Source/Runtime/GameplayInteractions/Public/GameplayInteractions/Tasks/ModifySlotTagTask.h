#pragma once

#include <GameplayInteractions/InteractionModifyTiming.h>
#include <GameplayInteractions/InteractionTagOperation.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/Tag.h>

namespace rocks {

// 자리의 실행 태그를 바꾸는 task다(UE FGameplayInteractionModifySlotTagTask —
// Docs/Design/SmartObject 6.5절). 자리를 보는 다른 tree에 지금 무엇을 하는지 알릴 때 쓴다. 되돌릴
// 때는 이 task가 실제로 바꾼 것만 되돌린다.
//
// 사용 예: 앉아 있는 동안 자리에 State.Sitting을 둔다: targetSlot을 `SmartObjectClaimedHandle`의
// slot에 묶고 tag = State.Sitting으로 둔다.
ROCKS_CLASS(DisplayName = "Modify Slot Tag")
class ROCKS_GAMEPLAYINTERACTIONS_API ModifySlotTagTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit ModifySlotTagTask(Allocator& allocator) noexcept : InteractionTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") ModifySlotTagTaskInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    InteractionModifyTiming timing = InteractionModifyTiming::OnEnterUndoOnExit;
    // 밖에서 멈춘 tree를 실패로 본다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool handleExternalStopAsFailure = true;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    InteractionTagOperation operation = InteractionTagOperation::Add;
    // 비면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag tag;
};

} // namespace rocks
