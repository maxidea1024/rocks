#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStep.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class BehaviorTreeComponent;
class BehaviorTreeTemplate;
class BtRuntimeNode;
class BtRuntimeTask;
struct BtInstance;

namespace detail {

// 듣는 쪽이 있는 동안 component 하나의 단계를 만든다(Docs/Design/AiRuntime 17.1절). 탐색이 거친
// 노드를 모아 두었다가 단계가 생길 때 넣는다. 할당에 실패하면 그 단계만 잃는다.
class ROCKS_AI_API BehaviorTreeStepWriter {
public:
    explicit BehaviorTreeStepWriter(Allocator& allocator) noexcept;

    // 트리를 새로 시작했다. 앞의 것을 모두 잊는다.
    void StartRun() noexcept;

    // --- 탐색이 거친 노드(UE StoreDebuggerSearchStep·StoreDebuggerRestart) ---

    // node가 result로 끝났다. 끝나지 않은 결과면 적지 않는다.
    void AddResult(const BtRuntimeNode& node, usize tree, BtNodeResult result) noexcept;
    // decorator가 가지를 막았다.
    void AddForbidden(const BtRuntimeNode& decorator, usize tree) noexcept;
    // node가 탐색을 요청했다. isAccepted가 거짓이면 버린 요청이다.
    void AddRequest(const BtRuntimeNode& node, usize tree, bool isAccepted) noexcept;

    // 탐색을 시작하는 지금의 blackboard를 담는다.
    void ReadBlackboard(const BehaviorTreeComponent& owner) noexcept;

    // 탐색이 하위 트리를 떠난다.
    void LeaveTree(const BehaviorTreeComponent& owner, usize tree) noexcept;
    // 그 탐색을 되돌렸다.
    void ForgetLeftTrees() noexcept {
        leftTrees_.Clear();
    }

    // --- 단계 ---

    // 지금 상태로 단계를 만든다. hasActiveNodes가 거짓이면 고를 노드가 없는 단계다.
    void Begin(const BehaviorTreeComponent& owner, uint64 number, uint64 run,
               bool hasActiveNodes) noexcept;
    // 만든 단계에서 task의 값을 다시 읽는다.
    void UpdateValues(const BehaviorTreeComponent& owner, const BtRuntimeTask& task,
                      usize tree) noexcept;
    // 만든 단계를 듣는 쪽에 준다. 없으면 아무 일도 없다.
    void Publish(const BehaviorTreeComponent& owner) noexcept;

private:
    // 트리 하나에서 거친 노드다. 요청과 탐색을 나누어 모은다.
    struct TreeFlow {
        explicit TreeFlow(Allocator& allocator) noexcept : requests(allocator), search(allocator) {
        }

        Array<BehaviorTreeStepFlow> requests;
        Array<BehaviorTreeStepFlow> search;
    };

    // template마다 한 번 만든 이름이다. 트리를 다시 시작할 때까지 template이 산다.
    struct KnownTree {
        const BehaviorTreeTemplate* tree = nullptr;
        SharedPtr<const BehaviorTreeStepInfo> info;
    };

    Result<TreeFlow*> FlowOf(usize tree) noexcept;
    Result<SharedPtr<const BehaviorTreeStepInfo>> InfoOf(const BehaviorTreeTemplate& tree) noexcept;
    Result<void> TryReadBlackboard(const BehaviorTreeComponent& owner) noexcept;
    Result<void> TryBegin(const BehaviorTreeComponent& owner, uint64 number, uint64 run,
                          bool hasActiveNodes) noexcept;
    Result<void> AddTree(const BehaviorTreeComponent& owner, usize tree, bool hasActiveNodes,
                         Array<BehaviorTreeStepTree>& out) noexcept;
    static Result<void> ReadActiveNodes(const BtInstance& instance,
                                        BehaviorTreeStepTree& out) noexcept;
    Result<void> TryUpdateValues(const BehaviorTreeComponent& owner, const BtRuntimeTask& task,
                                 usize tree) noexcept;
    // 단계에 넣을 것을 모은 결과다. 실패했으면 다음 단계를 버린다.
    void Collect(const Result<void>& result) noexcept;
    // 할당 실패를 한 번만 알린다.
    void Report(const Result<void>& result) noexcept;

    Allocator* allocator_;
    Array<TreeFlow> flows_;
    Array<KnownTree> knownTrees_;
    // 다음 단계 앞에서 떠난 하위 트리다. 떠난 차례라 안쪽이 앞이다.
    Array<BehaviorTreeStepTree> leftTrees_;
    SharedPtr<const BehaviorTreeStepBlackboard> blackboard_;
    SharedPtr<BehaviorTreeStep> pending_;
    // 다음 단계에 넣을 것 가운데 모으지 못한 것이 있다.
    bool isIncomplete_ = false;
    bool hasReported_ = false;
};

} // namespace detail
} // namespace rocks
