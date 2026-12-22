#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeReference.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.h>
#include <Tags/Tag.h>

namespace rocks {

// 상태가 도는 동안 다른 StateTree 에셋을 나란히 돌리는 task다(UE FStateTreeRunParallelStateTreeTask
// — Docs/Design/StateTree 11.17절). LinkedAsset 상태와 달리 이 상태의 자식도 함께 돈다. 그 tree가
// 끝나면 같은 결과로 끝난다. event 대기열은 함께 쓰고, 문맥 data·태그 사전·객체 접근은 부모
// 문맥에서 받는다.
//
// 나란히 도는 tree의 전환은 이 task의 transitionHandlingPriority 차례에 판정한다. 같은 event를 두
// tree가 기다리고 앞의 것이 소비하면 뒤의 것은 보지 못한다. Normal보다 낮추면 부모의 전환이 늘
// 먼저다(UE EventHandlingPriority).
//
// 부를 에셋의 template은 실행 전에 StateTreeInstanceData::AddLinkedTemplate로 넣는다. 같은 에셋이
// 이미 위에서 돌고 있으면 실패한다.
//
// 매개변수에는 binding을 걸 수 있다: 대상은 이 노드의 `parameters.이름`이고, stateTree의
// parameterOverrides에 든 것만 된다.
//
// 사용 예: "전투" 상태가 자식으로 이동을 고르는 동안 "조준" tree를 나란히 돌린다:
//   registry.SetReference(access, taskHandle, task->stateTree.asset, aimTree);
//   task->transitionHandlingPriority = StateTreeTransitionPriority::Low;
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeRunParallelStateTreeTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeRunParallelStateTreeTask(Allocator& allocator) noexcept
        : StateTreeTask(allocator), stateTree(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;
    Result<void> CompileInstance(StateTreeBuildContext& context,
                                 void* instance) const noexcept override;

    // 나란히 돌릴 tree와 바꿀 매개변수다. override 태그만 쓰면 비워 둔다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeReference stateTree;
    // 실행 쪽이 StateTreeInstanceData::SetLinkedOverrides로 바꿀 수 있게 하는 태그다. 맞는 항목이
    // 있으면 stateTree 대신 그 항목의 에셋과 매개변수를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag stateTreeOverrideTag;
    // 매개변수 binding을 Tick마다 다시 복사해 도는 tree의 전역 매개변수로 옮긴다. 끄면 들어갈 때의
    // 값 그대로다. 자는 부모를 깨우지는 않는다. override로 부른 tree에는 옮기지 않는다(UE
    // bShouldCopyParametersOnTick).
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool copyParametersOnTick = false;
    // 같은 일을 나가기 바로 앞에 한 번 한다(UE bShouldCopyParametersOnExitState).
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool copyParametersOnExitState = false;

private:
    // 늘 빈 값이다. 매개변수는 CompileInstance가 채운다.
    ROCKS_NATIVE() StateTreeRunParallelStateTreeTaskInstanceData instance_;
};

} // namespace rocks
