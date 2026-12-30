#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboardBase.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// blackboard key 값 시험 decorator다(UE UBTDecorator_Blackboard — Docs/Design/AiRuntime 8.4절).
// key 종류의 시험 종류(Basic·Arithmetic·Text)에 맞는 연산으로 조건을 본다. key가 바뀌면
// notifyObserver대로 흐름 중단을 요청한다.
//
// 사용 예(적이 있으면 가지를 연다):
//   blackboard.blackboardKey.selectedKeyName = targetKeyName;
//   blackboard.basicOperation = BasicKeyOperation::Set;
//   blackboard.flowAbortMode = BtFlowAbortMode::Both;
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorBlackboard : public BtDecoratorBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorBlackboard(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // Basic key 시험이다(UE BasicOperation — Bool·Object·Class·Vector·Rotator·Struct key).
    ROCKS_PROPERTY(Edit, Category = "Blackboard")
    BasicKeyOperation basicOperation = BasicKeyOperation::Set;

    // Arithmetic key 시험이다(UE ArithmeticOperation — Int·Float·Enum key).
    ROCKS_PROPERTY(Edit, Category = "Blackboard")
    ArithmeticKeyOperation arithmeticOperation = ArithmeticKeyOperation::Equal;

    // Text key 시험이다(UE TextOperation — Name·String key).
    ROCKS_PROPERTY(Edit, Category = "Blackboard")
    TextKeyOperation textOperation = TextKeyOperation::Equal;

    // Arithmetic 비교 값이다(UE IntValue·FloatValue — Int·Enum은 intValue, Float은 floatValue).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") int32 intValue = 0;

    ROCKS_PROPERTY(Edit, Category = "Blackboard") float floatValue = 0.0f;

    // Text 비교 값이다(UE StringValue). Enum key면 열거자 C++ 이름이고 만들기가 intValue를 그
    // 값으로 정한다(UE RefreshEnumBasedDecorator).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") String stringValue;

    // key가 바뀔 때 중단 요청 방식이다(UE NotifyObserver).
    ROCKS_PROPERTY(Edit, Category = "FlowControl")
    BtBlackboardRestart notifyObserver = BtBlackboardRestart::ResultChange;

protected:
    // 실행 노드를 만든다(conditionalLoop면 BtDecoratorConditionalLoop 실행 노드).
    Result<UniquePtr<BtRuntimeNode>> CreateConditionNode(BtBuildContext& context,
                                                         bool conditionalLoop) const noexcept;
};

} // namespace rocks
