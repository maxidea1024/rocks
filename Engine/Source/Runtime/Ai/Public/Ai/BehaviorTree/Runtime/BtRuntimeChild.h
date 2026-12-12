#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

// composite 실행 노드의 가지 하나다(UE FBTCompositeChild — Docs/Design/AiRuntime 3.5절).
// decorator·논리 연산은 composite의 목록 안 범위다(주입 decorator 포함).
struct BtRuntimeChild {
    // 자식 노드 실행 순번이다(composite 또는 task).
    BtExecutionIndex node = InvalidBtExecutionIndex;
    // BtRuntimeComposite::Decorators() 안 첫 번호와 수다.
    uint16 firstDecorator = 0;
    uint16 decoratorCount = 0;
    // BtRuntimeComposite::DecoratorOps() 안 첫 번호와 수다(0이면 모두 And).
    uint16 firstOperation = 0;
    uint16 operationCount = 0;
};

} // namespace rocks
