#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.h>
#include <Ai/Eqs/EnvQueryParametrizedRequest.h>
#include <GameplayInteractions/Ai/SmartObjectMoveTarget.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <Tags/TagQuery.h>

namespace rocks {

// 빈자리를 찾아 예약하고, 가서 쓰는 behavior tree task다(UE
// UBTTask_FindAndUseGameplayBehaviorSmartObject — Docs/Design/SmartObject 6.4절). 정의에
// StateTreeInteractionBehavior가 있는 자리만 쓴다. 자리의 StateTree가 성공하면 성공이고, 자리가
// 없거나, 가지 못했거나, 쓰다가 끊기면 실패다. task를 중단하면 쓰기도 멈춘다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYINTERACTIONS_API BtTaskFindAndUseSmartObject final
    : public BtTaskGameplayTaskBase {
    ROCKS_GENERATED_BODY()

public:
    // radius의 기본값(cm)이다.
    static constexpr float DefaultRadius = 500.0f;

    explicit BtTaskFindAndUseSmartObject(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 자리의 활동 태그가 맞아야 할 질의다. 비면 어느 활동이든 쓴다. EQS 질의를 쓰면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Smart Objects",
                   Help = "Query the activity tags of a slot must match. Not used with an EQS "
                          "query.")
    tags::TagQuery activityRequirements;
    // 이 우선순위로 예약한다. 더 낮은 우선순위의 예약은 빼앗는다.
    ROCKS_PROPERTY(Edit, Category = "Smart Objects", Help = "Priority used to claim the slot.")
    SmartObjectClaimPriority claimPriority = SmartObjectClaimPriority::Normal;
    // 자리를 고를 질의다. 결과는 Smart Object item이어야 하고, 점수 순서대로 예약해 본다. 비면
    // radius 안에서 찾는다.
    ROCKS_PROPERTY(Edit, Category = "Smart Objects",
                   Help = "Query that finds the slots. Without it the slots around the pawn are "
                          "used.")
    EnvQueryParametrizedRequest eqsRequest;
    // Pawn에서 이만큼(cm) 떨어진 상자 안에서 찾는다. EQS 질의가 있으면 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Smart Objects", Units = "Centimeters", Min = 1,
                   Help = "Distance searched around the pawn. Not used with an EQS query.")
    float radius = DefaultRadius;
    // 자리를 쓰기 전에 걸어갈 곳이다.
    ROCKS_PROPERTY(Edit, Category = "Smart Objects",
                   Help = "Where the pawn moves before it uses the slot.")
    SmartObjectMoveTarget moveTo = SmartObjectMoveTarget::Entrance;
};

} // namespace rocks
