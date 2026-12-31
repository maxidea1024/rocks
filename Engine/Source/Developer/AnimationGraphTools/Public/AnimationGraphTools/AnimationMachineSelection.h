#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

// 상태 기계 그래프에서 고른 노드들로 할 수 있는 것이다(Docs/Design/AnimationGraph 25.4절). 노드
// 메뉴의 명령을 보일지 정할 때 쓴다. 아무것도 고르지 않았으면 모두 거짓이다.
struct AnimationMachineSelection {
    // 모두 상태다. BuildAnimationSelfTransitions를 할 수 있다.
    bool isStates = false;
    // 모두 전이다.
    bool isTransitions = false;
    // 모두 두 노드를 잇는 화살표로 보이는 전이다. BuildAnimationTransitionReverse를 할 수 있다.
    bool isReversible = false;
    // 모두 전이일 때, 켜진 것과 끈 것이 있는지다. 속성을 읽을 수 없는 전이는 어느 쪽도 아니다.
    bool hasEnabled = false;
    bool hasDisabled = false;
    // Custom으로 섞는 전이 하나만 골랐으면 그 전이다. 아니면 0이다.
    Guid blendTransition;
    // blendTransition의 전이 그래프다. 아직 없으면 0이다.
    Guid blendGraph;
};

// graph의 노드 nodes를 보고 out을 채운다. 그래프에 없는 노드가 있으면 모두 거짓이다. nodes의 차례는
// 상관없다.
//
// 사용 예:
//   AnimationMachineSelection selection;
//   if (ReadAnimationMachineSelection(view, catalog, graph, selected, allocator, selection) &&
//       selection.isStates) {
//       menu.AddCommand(CreateSelfTransitionCommand, commands);
//   }
//
// 오류: 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> ReadAnimationMachineSelection(
    const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog, Guid graph,
    Span<const Guid> nodes, Allocator& allocator, AnimationMachineSelection& out) noexcept;

} // namespace rocks
