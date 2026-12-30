#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Meta/Annotations.h>

namespace rocks {

// 가지 decorator 논리 연산 하나다(UE FBTDecoratorLogic — Docs/Design/AiRuntime 3.4절). 가지의
// 연산 목록이 비면 모든 decorator의 And다.
//
// 사용 예(decorator 0 또는 1):
//   ops: {Or, 2}, {Test, 0}, {Test, 1}
ROCKS_STRUCT()
struct ROCKS_AI_API BtDecoratorLogic {
    ROCKS_GENERATED_BODY()

    // 연산 종류다.
    ROCKS_PROPERTY(Edit, Category = "Logic")
    BtDecoratorLogicOp operation = BtDecoratorLogicOp::Invalid;
    // Test면 decorator 번호(가지 안), And·Or·Not이면 뒤따르는 연산 수다.
    ROCKS_PROPERTY(Edit, Category = "Logic") uint16 number = 0;
};

} // namespace rocks
