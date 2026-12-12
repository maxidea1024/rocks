#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

class BtRuntimeAuxiliary;
class BtRuntimeTask;

// 탐색이 모으는 보조 노드·병렬 task 활성 갱신이다(UE FBehaviorTreeSearchUpdate — Docs/Design/
// AiRuntime 4.2절). 탐색 중 바로 적용하지 않고 모아서 짝(Add 뒤 Remove)을 없앤 뒤 적용한다.
struct BtSearchUpdate {
    // 보조 노드(decorator·service)다. taskNode와 둘 중 하나다.
    const BtRuntimeAuxiliary* auxNode = nullptr;
    // 병렬 task다(AI2c).
    const BtRuntimeTask* taskNode = nullptr;
    uint16 instanceIndex = 0;
    BtNodeUpdateMode mode = BtNodeUpdateMode::Unknown;
    // 다른 갱신을 다 적용한 뒤 적용한다(service의 Add — UE bPostUpdate).
    bool postUpdate = false;
    // 적용할 필요가 없었다(이미 활성인 Add·비활성인 Remove — UE bApplySkipped).
    bool applySkipped = false;
};

} // namespace rocks
