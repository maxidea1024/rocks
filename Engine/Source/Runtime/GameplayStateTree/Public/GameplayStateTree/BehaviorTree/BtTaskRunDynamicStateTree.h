#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

class BehaviorTreeComponent;
class BtRuntimeComposite;
struct BtStateTreeSetup;

// 실행 중에 정한 StateTree를 돌리는 behavior tree task다(UE UBTTask_RunDynamicStateTree —
// Docs/Design/StateTree 12.9절). 정하기 전에는 실패한다. 스키마는 가리지 않는다. 문맥 data
// `Actor`·`AiController`와 외부 data는 BtTaskRunStateTree와 같이 주고, 다른 문맥 data는
// BtStateTreeSetup::setContextData가 넣는다.
//
// 사용 예:
//   auto setup = SharedPtr<BtStateTreeSetup>::TryMake(allocator, allocator);
//   setup.Value()->templ = patrolTemplate;
//   world.With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& tree) noexcept {
//       return BtTaskRunDynamicStateTree::SetDynamicStateTree(tree, patrolTag, setup.Value());
//   });
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API BtTaskRunDynamicStateTree final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRunDynamicStateTree(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // owner가 지금 쌓은 트리들에서 injectionTag가 tag인 task가 돌릴 tree를 setup으로 바꾼다(UE
    // SetDynamicStateTree). startingNode가 있으면 그 composite 아래만 본다. 활성 task는 앞의 tree를
    // 멈추고 다시 실행하고, 나머지는 다음에 실행할 때부터 새것을 쓴다. 빈 setup은 tree 없음이다.
    // 하나라도 바꾸었으면 참이다. 빈 tag는 아무것도 바꾸지 않는다. tree의 노드 안에서 불러도 된다.
    static bool SetDynamicStateTree(BehaviorTreeComponent& owner, const tags::Tag& tag,
                                    SharedPtr<const BtStateTreeSetup> setup,
                                    const BtRuntimeComposite* startingNode = nullptr) noexcept;

    // SetDynamicStateTree가 이 task를 찾는 태그다. 정확히 같아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Node") tags::Tag injectionTag;
};

} // namespace rocks
