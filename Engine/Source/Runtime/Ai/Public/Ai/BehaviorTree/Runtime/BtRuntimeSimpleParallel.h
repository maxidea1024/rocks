#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtParallelMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>

namespace rocks {

class BtRuntimeTask;

// BtSimpleParallel의 main task 가지 번호다(UE EBTParallelChild::MainTask).
inline constexpr int32 BtParallelMainTask = 0;

// BtSimpleParallel의 배경 트리 가지 번호다(UE EBTParallelChild::BackgroundTree).
inline constexpr int32 BtParallelBackgroundTree = 1;

// BtSimpleParallel 자식 수 상한이다(main task와 배경 트리 — UE 편집기 핀 둘).
inline constexpr usize BtParallelMaxChildren = 2;

// BtSimpleParallel의 실행 노드다(UE UBTComposite_SimpleParallel — Docs/Design/AiRuntime 5.6절).
// main task가 InProgress면 병렬 task로 등록하고 배경 트리를 탐색하게 한다.
class ROCKS_AI_API BtRuntimeSimpleParallel final : public BtRuntimeComposite {
public:
    explicit BtRuntimeSimpleParallel(BtParallelMode finishMode) noexcept;

    BtParallelMode FinishMode() const noexcept {
        return finishMode_;
    }

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtParallelMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtParallelMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;

    // 처음이면 main task, main이 돌거나 배경 강제면 배경 트리, 반복 표지면 main task, 아니면
    // 부모로 돌아간다. 같은 탐색에서 같은 자식을 다시 고르면 탐색을 미룬다(UE).
    int32 NextChild(BtSearchData& search, int32 previousChild,
                    BtNodeResult lastResult) const noexcept override;

    // main 가지면 main task 반복 표지를 켠다(기반 override는 쓰지 않는다 — UE).
    void SetChildOverride(BtSearchData& search, int32 index) const noexcept override;

    // 흐름 중단을 못 한다(UE).
    bool CanAbortLowerPriority() const noexcept override {
        return false;
    }

    bool CanAbortSelf() const noexcept override {
        return false;
    }

    // main 가지 아래에는 하위 트리를 push하지 않는다(UE).
    bool CanPushSubtree(BehaviorTreeComponent& owner, uint8* memory,
                        int32 childIndex) const noexcept override {
        (void)owner;
        (void)memory;
        return childIndex != BtParallelMainTask;
    }

    // main은 task, 자식은 둘 이하다(5.6절 — AID21).
    Result<void> CheckChildren(StringView assetName) const noexcept override;

    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

protected:
    void NotifyChildExecution(BehaviorTreeComponent& owner, uint8* memory, int32 childIndex,
                              BtNodeResult& result) const noexcept override;
    void NotifyNodeDeactivation(BtSearchData& search, BtNodeResult& result) const noexcept override;
    bool CanNotifyDecoratorsOnDeactivation(BtSearchData& search, int32 childIndex,
                                           BtNodeResult& result) const noexcept override;

private:
    const BtRuntimeTask* MainTask() const noexcept;

    BtParallelMode finishMode_;
};

} // namespace rocks
