#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtMemoryBlock.h>
#include <Ai/BehaviorTree/Runtime/BtParallelTask.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

namespace rocks {

class BehaviorTreeTemplate;
class BtRuntimeAuxiliary;
class BtRuntimeComposite;
class BtRuntimeNode;
class BtRuntimeTask;
struct BtSearchData;

// instance stack의 실행 instance 하나다(UE FBehaviorTreeInstance — Docs/Design/AiRuntime 4.2절).
// template 하나를 돌리는 상태(활성 노드·활성 보조 노드·node memory)다.
//
// 스레드: component(World 게임 스레드) 전용이다.
struct ROCKS_AI_API BtInstance {
    explicit BtInstance(Allocator& allocator) noexcept
        : activeAuxNodes(allocator), parallelTasks(allocator) {
    }

    BtInstance(BtInstance&&) noexcept = default;
    BtInstance& operator=(BtInstance&&) noexcept = default;

    // 그 실행 순번이 실행 중 활성 task·Active 병렬 task·활성 보조 노드인지다(UE HasActiveNode —
    // 이 순서로 본다).
    bool HasActiveNode(BtExecutionIndex executionIndex) const noexcept;

    // 병렬 task 목록이다(UE GetParallelTasks — Docs/Design/AiRuntime 5.5절).
    Span<const BtParallelTask> ParallelTasks() const noexcept {
        return parallelTasks.View();
    }

    // 목록 끝에 더한다(UE AddToParallelTasks). 용량(push 때 병렬 칸마다 2)을 넘으면 계약 위반이라
    // 거짓이다(부르는 쪽이 Error 로그). 순회 중 더하기는 계약 위반이다.
    bool AddToParallelTasks(const BtRuntimeTask& task, BtTaskStatus status) noexcept;

    // index번을 지운다(UE RemoveParallelTaskAt — 순회 중이면 지금 항목만).
    void RemoveParallelTaskAt(usize index) noexcept;

    // index번을 Aborting으로 둔다(UE MarkParallelTaskAsAbortingAt).
    void MarkParallelTaskAsAbortingAt(usize index) noexcept;

    // 병렬 항목마다 callback(const BtParallelTask&, usize index)을 부른다(UE
    // ExecuteOnEachParallelTask). callback이 지금 항목을 지웠으면 번호를 하나 물린다.
    template <class Callback>
    void ForEachParallelTask(Callback&& callback) noexcept {
        for (usize index = 0; index < parallelTasks.Size(); ++index) {
            const BtParallelTask item = parallelTasks[index];
            iteratingParallelTask = static_cast<int32>(index);
            callback(item, index);
            iteratingParallelTask = -1;
            const bool stillValid =
                index < parallelTasks.Size() && parallelTasks[index].taskNode == item.taskNode;
            if (!stillValid) {
                --index;
            }
        }
    }

    // 이 instance의 Add 대기를 지우고 활성 보조 노드마다 Remove를 넣는다(UE DeactivateNodes).
    void DeactivateNodes(BtSearchData& search, uint16 instanceIndex) const noexcept;

    // 활성 보조 노드 목록이다(UE ActiveAuxNodes — 순회 중 바꾸지 않는다).
    Span<const BtRuntimeAuxiliary* const> ActiveAuxNodes() const noexcept {
        return activeAuxNodes.View();
    }

    bool IsAuxNodeActive(const BtRuntimeAuxiliary& node) const noexcept;

    // 목록에 넣고 뺀다(용량은 push 때 template 보조 노드 수만큼 잡는다 — 4.11절).
    void AddToActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept;
    void RemoveFromActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept;

    void ResetActiveAuxNodes() noexcept {
        activeAuxNodes.Clear();
    }

    // node의 instance memory·special memory다.
    uint8* NodeMemory(const BtRuntimeNode& node) const noexcept;
    uint8* SpecialMemory(const BtRuntimeNode& node) const noexcept;

    const BehaviorTreeTemplate* tree = nullptr;
    const BtRuntimeComposite* rootNode = nullptr;
    // 활성 노드다(없으면 null — 처음·반복 시작).
    const BtRuntimeNode* activeNode = nullptr;
    BtActiveNode activeNodeType = BtActiveNode::Composite;
    Array<const BtRuntimeAuxiliary*> activeAuxNodes;
    // 배경에서 도는 병렬 task다(5.5절).
    Array<BtParallelTask> parallelTasks;
    BtMemoryBlock instanceMemory;
    // 이 instance를 올린 하위 트리 task다(UE DeactivationNotify — 끝날 때 그 OnTaskFinished hook,
    // 6.2절). 뿌리 instance는 null이다.
    const BtRuntimeTask* deactivationNotify = nullptr;
    // BtInstanceId 기록 번호다.
    uint16 instanceIdIndex = 0;
    // 보조 노드 목록 순회 중이다(순회 중 변경 검사 — 계약 위반).
    bool iteratingAuxNodes = false;
    // 순회 중인 병렬 항목 번호다(없으면 -1 — 순회 중 변경 검사).
    int32 iteratingParallelTask = -1;
};

} // namespace rocks
