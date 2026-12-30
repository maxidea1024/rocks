#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// 두 blackboard 위치 사이에 navigation 경로가 있는지가 조건인 decorator다(UE
// UBTDecorator_DoesPathExist — Docs/Design/AiRuntime 8.13절). 질의 방식은 navmesh raycast,
// 계층 질의(Rocks는 부분 경로 금지 경로 찾기 — 8.14절), 경로 찾기다. 중단 모드는 None만이다.
// blackboardKeyA의 기본 key는 SelfActor다(8.17절).
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorDoesPathExist final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorDoesPathExist(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 출발점이다(UE BlackboardKeyA, 기본 SelfActor).
    ROCKS_PROPERTY(Edit, Category = "Condition") BlackboardKeySelector blackboardKeyA;
    // 도착점이다(UE BlackboardKeyB).
    ROCKS_PROPERTY(Edit, Category = "Condition") BlackboardKeySelector blackboardKeyB;
    // 질의 방식이다(UE PathQueryType — BtPathExistenceQueryType, 기본 HierarchicalQuery).
    ROCKS_PROPERTY(Edit, Category = "Condition") ValueOrBlackboardKeyEnum pathQueryType;
    // 참이면 filter를 쓰고, 거짓이면 controller 기본 filter다(UE FilterClass None — AID42).
    ROCKS_PROPERTY(Edit, Category = "Node") bool overrideFilter = false;
    // 질의 filter다(UE FilterClass 자리).
    ROCKS_PROPERTY(Edit, Category = "Node") NavQueryFilter filter;
};

} // namespace rocks
