#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// BehaviorTreeRecorder에 거는 중단점 하나다(Docs/Design/AiRuntime 17.3절). 노드가 활성 경로에
// 들어올 때 맞는다. 실행 순번은 트리를 고치면 달라지므로, 편집기는 고칠 때마다 다시 준다.
//
// 사용 예:
//   recorder.AddBreakpoint({treeAsset, node.ExecutionIndex()});
struct BehaviorTreeBreakpoint {
    // 트리 에셋이다(BehaviorTreeStepInfo::asset).
    ObjectHandle asset;
    BtExecutionIndex node = InvalidBtExecutionIndex;

    friend constexpr bool operator==(const BehaviorTreeBreakpoint&,
                                     const BehaviorTreeBreakpoint&) noexcept = default;
};

} // namespace rocks
