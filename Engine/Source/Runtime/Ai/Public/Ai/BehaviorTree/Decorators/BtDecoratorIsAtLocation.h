#pragma once

#include <Ai/AiDistanceType.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>

namespace rocks {

// AI Pawn이 blackboard 위치(Actor 또는 위치)에 있는지가 조건인 decorator다(UE
// UBTDecorator_IsAtLocation — Docs/Design/AiRuntime 8.13절). 경로 기반 판정은 경로 추종의 도착
// 판정이고, 아니면 geometricDistanceType 축의 거리다. 아무것도 관찰하지 않아 중단 모드는 None이다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorIsAtLocation final : public BtDecoratorBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorIsAtLocation(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 도착으로 보는 거리(cm)다(UE AcceptableRadius, 기본 50).
    ROCKS_PROPERTY(Edit, Category = "Condition", Units = "Centimeters")
    float acceptableRadius = 50.0f;
    // 기하 판정의 거리 축이다(UE GeometricDistanceType, 기본 Distance3D).
    ROCKS_PROPERTY(Edit, Category = "Condition")
    AiDistanceType geometricDistanceType = AiDistanceType::Distance3D;
    // Actor 목표가 nav agent면 그 nav agent 위치로 잰다(UE bUseNavAgentGoalLocation, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Condition") ValueOrBlackboardKeyBool useNavAgentGoalLocation;
    // 참이면 경로 추종 도착 판정, 거짓이면 기하 거리다(UE bPathFindingBasedTest, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Condition") ValueOrBlackboardKeyBool pathFindingBasedTest;
    // 반경을 provider에서 읽는다(UE bUseParametrizedRadius — Docs/Design/AiRuntime 11.12절).
    ROCKS_PROPERTY(Edit, Category = "Condition",
                   Help = "Read the acceptable radius from the data provider.")
    bool useParametrizedRadius = false;
    // provider 반경이다(UE ParametrizedAcceptableRadius — provider가 있고 Pawn이 있을 때, 주인은
    // Pawn).
    ROCKS_PROPERTY(Edit, Category = "Condition",
                   Help = "Acceptable radius supplied by a data provider.")
    AiDataProviderFloatValue parametrizedAcceptableRadius;
};

} // namespace rocks
