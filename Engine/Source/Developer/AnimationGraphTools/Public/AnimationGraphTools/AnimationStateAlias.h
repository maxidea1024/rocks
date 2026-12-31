#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

// 상태 기계 그래프 graph의 별칭 alias가 가리키는 상태와 분기점의 id를 out 끝에 더한다. 모든 상태를
// 가리키는 별칭이면 그래프의 상태와 분기점 모두다(id 순). 아니면 적힌 차례대로이고, 없는 노드와
// 되풀이한 id는 뺀다. 컴파일러가 보는 것과 같다.
//
// 사용 예:
//   Array<Guid> states(allocator);
//   if (auto read = CollectAliasedAnimationStates(view, catalog, graph, node, states); !read) {
//       return read;
//   }
//
// 오류: 그래프가 없거나 alias가 별칭이 아님 InvalidArgument, 속성을 읽을 수 없음, 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAliasedAnimationStates(const nodegraph::GraphReadView& view,
                              const AnimationGraphCatalog& catalog, Guid graph,
                              const nodegraph::GraphNode& alias, Array<Guid>& out) noexcept;

// 별칭이 가리킬 수 있는 상태 하나다(Docs/Design/AnimationGraph 25.6절).
struct AnimationAliasChoice {
    explicit AnimationAliasChoice(Allocator& allocator) noexcept : name(allocator) {
    }

    Guid state;
    // 노드의 제목이다. 이름이 없는 상태면 종류의 이름이다.
    String name;
    // 별칭에 적혀 있는지다. 모든 상태를 가리키는 별칭이어도 적힌 것만 본다.
    bool isChosen = false;
};

// 상태 기계 그래프 graph의 상태와 별칭 alias가 그것을 가리키는지를 out 끝에 더한다. 차례는
// 이름순이고, 같으면 id 순이다. 분기점은 별칭에 이미 적힌 것만 더한다.
//
// 사용 예:
//   Array<AnimationAliasChoice> choices(allocator);
//   if (auto read = CollectAnimationAliasChoices(view, catalog, graph, node, choices); !read) {
//       return read;
//   }
//
// 오류: CollectAliasedAnimationStates와 같다. 실패하면 out에 더하다 만 것이 남는다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> CollectAnimationAliasChoices(
    const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog, Guid graph,
    const nodegraph::GraphNode& alias, Array<AnimationAliasChoice>& out) noexcept;

// 별칭 alias가 states를 가리키게 하거나(isChosen) 가리키지 않게 하는 명령을 out 끝에 더한다.
// 그래프에 없는 state는 건너뛴다. 별칭에 적혀 있으나 그래프에서 없어진 상태는 함께 지운다. 이미
// 그렇게 되어 있으면 더하지 않는다. 다른 속성은 그대로다.
//
// 사용 예:
//   nodegraph::GraphCommandList list(allocator);
//   if (auto built = BuildAnimationAliasStates(view, catalog, graph, alias, {&state, 1}, true,
//                                              allocator, list);
//       !built) {
//       return built;
//   }
//
// 오류: CollectAliasedAnimationStates와 같다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
BuildAnimationAliasStates(const nodegraph::GraphReadView& view,
                          const AnimationGraphCatalog& catalog, Guid graph, Guid alias,
                          Span<const Guid> states, bool isChosen, Allocator& allocator,
                          nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
