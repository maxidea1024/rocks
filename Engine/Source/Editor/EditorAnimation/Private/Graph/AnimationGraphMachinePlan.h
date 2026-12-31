#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationConditionText.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

} // namespace rocks

namespace rocks::editor {

// 고른 전이나 별칭의 Details 줄을 정하는 것이다(Docs/Design/AnimationGraph 25.6절). 다른 종류의
// 노드면 모두 비어 있다.
struct AnimationGraphMachinePlan {
    explicit AnimationGraphMachinePlan(Allocator& allocator) noexcept : states(allocator) {
    }

    // 고른 전이 가운데 켜진 것과 끈 것이 있는지다.
    bool hasEnabled = false;
    bool hasDisabled = false;
    // 분기점으로 가는 전이가 있는지다. 섞기와 알림은 분기점에서 나가는 전이의 것이다.
    bool entersJunction = false;
    // 전이 하나만 골랐으면 그것의 조건, 조건 그래프, 전이 그래프다. 없는 그래프는 0이다.
    AnimationConditionText condition;
    Guid conditionGraph;
    Guid blendGraph;
    // 별칭 하나만 골랐으면 그것이 가리킬 수 있는 상태다.
    Array<AnimationAliasChoice> states;
};

// 문서에서 kind인 노드 nodes를 읽어 out을 채운다. out은 비어 있다. nodes는 비어 있지 않다.
//
// 사용 예:
//   AnimationGraphMachinePlan plan(allocator);
//   if (auto read = ReadAnimationGraphMachinePlan(view, catalog, kind, nodes, allocator, plan);
//       !read) {
//       return read;
//   }
//
// 오류: 문서에 없는 노드 NotFound, 속성을 읽을 수 없음, 할당 실패.
Result<void> ReadAnimationGraphMachinePlan(const nodegraph::GraphReadView& view,
                                           const AnimationGraphCatalog& catalog,
                                           AnimationNodeKind kind,
                                           Span<const AnimationGraphMemberNode> nodes,
                                           Allocator& allocator,
                                           AnimationGraphMachinePlan& out) noexcept;

} // namespace rocks::editor
