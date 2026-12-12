#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Core/Text/Name.h>

namespace rocks {

// BtTaskRunBehaviorDynamic의 실행 노드다(UE UBTTask_RunBehaviorDynamic — Docs/Design/AiRuntime
// 3.4절). 기본 하위 트리는 같은 template 묶음 안 번호다(3.6절). 태그 교체·실행 동작은 AI2d다.
class ROCKS_AI_API BtRuntimeRunBehaviorDynamic final : public BtRuntimeTask {
public:
    BtRuntimeRunBehaviorDynamic(Name injectionTag, BtTemplateIndex defaultSubtree) noexcept
        : injectionTag_(injectionTag), defaultSubtree_(defaultSubtree) {
    }

    // 하위 트리를 바꿀 때 찾는 태그다(UE InjectionTag).
    Name InjectionTag() const noexcept {
        return injectionTag_;
    }

    // 기본 하위 트리 template 번호다(참조가 비면 InvalidBtTemplateIndex).
    BtTemplateIndex DefaultSubtreeTemplate() const noexcept {
        return defaultSubtree_;
    }

private:
    Name injectionTag_;
    BtTemplateIndex defaultSubtree_;
};

} // namespace rocks
