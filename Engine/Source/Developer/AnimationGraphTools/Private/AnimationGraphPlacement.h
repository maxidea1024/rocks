#pragma once

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Optional.h>
#include <NodeGraph/GraphDocument.h>

// 노드를 놓을 수 있는 곳이다(Docs/Design/AnimationGraph 16.3절). 화면의 판정과 컴파일러가 함께
// 쓴다.
namespace rocks {

// 접히지 않은 그래프의 역할이다. 접힌 그래프와 모르는 역할이면 비어 있다.
Optional<AnimationGraphRole> AnimationRoleOf(const nodegraph::Graph& graph) noexcept;

// role인 그래프에 type 노드를 둘 수 있는지다.
bool CanPlaceAnimationNode(AnimationGraphRole role, const AnimationNodeType& type) noexcept;

// role인 그래프에 재경유와 접힌 그래프를 둘 수 있는지다.
constexpr bool CanPlaceCommonNodes(AnimationGraphRole role) noexcept {
    return role != AnimationGraphRole::StateMachine;
}

} // namespace rocks
