#pragma once

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Script/BtScriptCallState.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

// 스크립트가 부르는 함수가 자기 component와 실행 노드에 닿는 도우미다(Docs/Design/AiRuntime
// 14.3절·14.12절).
namespace rocks {

// 호출 상태의 노드 이름이다(떨어졌으면 "(detached)" — 로그).
inline StringView BtScriptNodeName(const BtScriptCallState& call) noexcept {
    return call.node != nullptr ? call.node->NodeName() : StringView("(detached)");
}

// 호출 상태의 component와 실행 노드로 function(component, node)을 부른다. Node는 이 객체를 쓰는
// 실행 노드의 기반이다(BtScriptTask면 BtRuntimeTask). 떨어졌거나 component를 빌리지 못하면(파괴
// 대기 등) 거짓이다.
//
// 사용 예:
//   WithBtScriptOwner<BtRuntimeService>(call, [&](BehaviorTreeComponent& component,
//                                                 const BtRuntimeService& node) noexcept { ... });
template <class Node, class Function>
bool WithBtScriptOwner(const BtScriptCallState& call, Function&& function) noexcept {
    if (call.node == nullptr || call.world == nullptr) {
        return false;
    }

    const Node& node = *static_cast<const Node*>(call.node);
    auto done = call.world->With<BehaviorTreeComponent>(
        call.component,
        [&](BehaviorTreeComponent& component) noexcept { function(component, node); });
    return done.IsOk();
}

} // namespace rocks
