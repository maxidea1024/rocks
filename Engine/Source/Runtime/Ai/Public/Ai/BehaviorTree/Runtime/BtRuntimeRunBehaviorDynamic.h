#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Base/Guid.h>

namespace rocks {

// BtTaskRunBehaviorDynamic의 실행 노드다(UE UBTTask_RunBehaviorDynamic — Docs/Design/AiRuntime
// 3.4절·6.3절). 실행할 하위 트리는 component의 할당(BehaviorTreeComponent::SetDynamicSubtree)이
// 있으면 그것, 없으면 기본 하위 트리(자기 묶음 안 번호)다. 하위 트리의 뿌리 decorator는 쓰지
// 않는다(UE).
class ROCKS_AI_API BtRuntimeRunBehaviorDynamic final : public BtRuntimeTask {
public:
    BtRuntimeRunBehaviorDynamic(const Guid& injectionTag, BtTemplateIndex defaultSubtree) noexcept
        : injectionTag_(injectionTag), defaultSubtree_(defaultSubtree) {
    }

    // 하위 트리를 바꿀 때 찾는 태그의 안정 id다(UE InjectionTag — 빈 Guid는 태그 없음).
    const Guid& InjectionTag() const noexcept {
        return injectionTag_;
    }

    // 기본 하위 트리 template 번호다(참조가 비면 InvalidBtTemplateIndex).
    BtTemplateIndex DefaultSubtreeTemplate() const noexcept {
        return defaultSubtree_;
    }

    // 지금 하위 트리를 push한다(UE ExecuteTask). 트리가 없으면 Warning 로그 뒤 Failed, 뿌리
    // decorator가 있으면 Error 로그 뒤 계속한다, push 실패는 Failed다.
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

    const BtRuntimeRunBehaviorDynamic* AsRunBehaviorDynamic() const noexcept override {
        return this;
    }

    // "subtree: {이름}"(없으면 None)이다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    Guid injectionTag_;
    BtTemplateIndex defaultSubtree_;
};

} // namespace rocks
