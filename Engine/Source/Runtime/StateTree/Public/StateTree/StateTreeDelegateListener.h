#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 다른 노드의 알림을 듣는 쪽이다(UE FStateTreeDelegateListener — Docs/Design/StateTree 9.12절).
// evaluator나 task의 instance 멤버로 두고, 에셋 binding으로 앞서 갱신되는 노드의
// StateTreeDelegateDispatcher 멤버나 task의 끝남(StateTreePropertyBinding::completion)에 잇는다.
// 노드는 StateTreeExecutionContext::BindDelegate로 콜백을 묶는다. 묶어야만 하는 listener는
// ROCKS_PROPERTY(BindInput)으로 둔다(잇지 않으면 컴파일 Error).
//
// 사용 예(instance struct 멤버와 task EnterState):
//   ROCKS_PROPERTY(Edit, Category = "Event") StateTreeDelegateListener arrived;
//
//   auto bound = context.BindDelegate(
//       context.InstanceDataAs<WaitInstance>(*this)->arrived,
//       StateTreeDelegateCallback::CreateLambda([this](StateTreeExecutionContext& now) noexcept {
//           now.FinishTask(*this, StateTreeFinishTaskType::Succeeded);
//       }));
//
// 다른 template의 instance로 옮기지 않는다. 형식을 정확히 이 struct로 알아보므로 상속할 수 없다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeDelegateListener final {
    ROCKS_GENERATED_BODY()

    // dispatcher에 이어졌는지다. 아니면 콜백을 묶어도 불리지 않는다.
    bool IsBound() const noexcept {
        return dispatcher.IsValid();
    }

    // 듣는 dispatcher 번호와, template 안에서 이 listener의 번호다. 컴파일이 instance 기본값에
    // 채운다.
    ROCKS_NATIVE() StateTreeIndex16 dispatcher;
    ROCKS_NATIVE() StateTreeIndex16 index;
};

} // namespace rocks
