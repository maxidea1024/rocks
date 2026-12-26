#pragma once

#include "BtStateTreeRun.h"

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtNodeInstance.h>
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Tags/Tag.h>

namespace rocks {

// BtTaskRunStateTree와 BtTaskRunDynamicStateTree의 node memory다.
struct BtRunStateTreeMemory {
    BtNodeInstanceKey run = InvalidBtNodeInstanceKey;
    // 마지막 실행이 끝난 결과다. 아직이면 InProgress다.
    BtNodeResult result = BtNodeResult::InProgress;
};

// BtTaskRunStateTree와 BtTaskRunDynamicStateTree의 실행 노드다(Docs/Design/StateTree 12.9절).
class BtRuntimeRunStateTree final : public BtRuntimeTask {
public:
    // setup은 처음 돌릴 tree다(없으면 null). allocator는 이 노드보다 오래 산다.
    BtRuntimeRunStateTree(Allocator& allocator, SharedPtr<const BtStateTreeSetup> setup,
                          const tags::Tag& injectionTag) noexcept;

    const tags::Tag& InjectionTag() const noexcept {
        return injectionTag_;
    }

    // memory의 실행이다. 만들지 못했으면 null이다.
    static SharedPtr<BtStateTreeRun> RunOf(const BehaviorTreeComponent& owner,
                                           const uint8* memory) noexcept;

    // 도는 task가 다음 Tick에 정한 tree로 다시 시작하게 한다. behavior tree를 깨운다.
    void RestartRun(BehaviorTreeComponent& owner, uint8* memory) const noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtRunStateTreeMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtRunStateTreeMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override;
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override;
    // "state tree: {이름}"이다. 정하지 않았으면 None이다.
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    void WarnNoTree() const noexcept;

    Allocator& allocator_;
    SharedPtr<const BtStateTreeSetup> setup_;
    tags::Tag injectionTag_;
};

} // namespace rocks
