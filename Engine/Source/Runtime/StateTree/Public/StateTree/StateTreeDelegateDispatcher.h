#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// task가 "일이 일어났다"고 알리는 쪽이다(UE FStateTreeDelegateDispatcher — Docs/Design/StateTree
// 9.12절). evaluator나 task의 instance 멤버로 둔다. 다른 노드의 StateTreeDelegateListener나 상태의
// OnDelegate 전환이 에셋 binding으로 이 멤버를 듣는다. 듣는 쪽이 없으면 알려도 아무 일이 없다.
//
// 사용 예(instance struct 멤버와 task Tick):
//   ROCKS_PROPERTY(Edit, Category = "Event") StateTreeDelegateDispatcher onArrived;
//
//   context.BroadcastDelegate(context.InstanceDataAs<MoveInstance>(*this)->onArrived);
//
// 다른 template의 instance로 옮기지 않는다(번호는 그 template의 것이다). 형식을 정확히 이 struct로
// 알아보므로 상속할 수 없다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeDelegateDispatcher final {
    ROCKS_GENERATED_BODY()

    // 듣는 쪽이 하나라도 있는지다.
    bool IsBound() const noexcept {
        return index.IsValid();
    }

    // template 안의 dispatcher 번호다. 컴파일이 instance 기본값에 채운다.
    ROCKS_NATIVE() StateTreeIndex16 index;
};

} // namespace rocks
