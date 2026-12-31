#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 상태 기계의 그래프를 고치는 메뉴 명령이다(Docs/Design/AnimationGraph 25.4절). 명령은 목록에
// 더하기만 한다. 목록 하나를 실행하면 실행 취소도 하나다.
namespace rocks {

class AnimationGraphCatalog;

// 상태 기계 그래프 graph의 상태 states마다 자기 자신으로 가는 전이를 만드는 명령을 out 끝에 더한다.
// 상태는 자기 자신에 바로 이을 수 없으므로, 그 상태를 가리키는 별칭을 옆에 만들고 별칭에서 상태로
// 전이를 잇는다. 전이는 자기 자신으로 갈 수 있고(allowSelf), 다시 들어가기까지의 최소 시간은
// 0이다. 조건은 비어 있으므로 사용자가 채운다. states에 같은 상태가 두 번 있으면 안 된다.
//
// 사용 예:
//   nodegraph::GraphCommandList list(allocator);
//   if (auto built = BuildAnimationSelfTransitions(view, layout, catalog, graph, selected, ids,
//                                                  allocator, list); !built) { return built; }
//   auto patch = mutator.Execute(source, mutator.Revision(), list);
//
// 오류: 그래프가 없거나 states에 그 그래프의 상태가 아닌 것이 있음 InvalidArgument, 전이나 별칭의
// 종류가 등록되지 않음 NotFound, ids와 할당의 오류. 실패하면 out에 쓰다 만 명령이 남는다(부르는
// 쪽이 버린다).
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> BuildAnimationSelfTransitions(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout& layout,
    const AnimationGraphCatalog& catalog, Guid graph, Span<const Guid> states,
    nodegraph::GraphIdSource& ids, Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

// 전이 transitions의 출발과 도착을 서로 바꾸는 명령을 out 끝에 더한다. 조건, 설정, 전이 그래프는
// 그대로다. transitions에 같은 전이가 두 번 있으면 안 된다.
//
// 오류: 두 노드를 잇는 화살표로 보이는 전이(nodegraph::FindGraphLinkEnds)가 아닌 것이 있으면
// InvalidArgument, 할당 실패. 실패하면 out에 쓰다 만 명령이 남는다(부르는 쪽이 버린다).
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> BuildAnimationTransitionReverse(
    const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog, Guid graph,
    Span<const Guid> transitions, Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

// 전이 transitions를 끄거나(isDisabled) 켜는 명령을 out 끝에 더한다. 끈 전이는 실행할 때 없는
// 것으로 본다. 이미 그런 전이에는 명령을 더하지 않는다. 나머지 속성은 그대로다.
//
// 오류: 그 그래프의 전이가 아닌 것이 있으면 InvalidArgument, 속성을 읽을 수 없음, 할당 실패.
// 실패하면 out에 쓰다 만 명령이 남는다(부르는 쪽이 버린다).
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
BuildAnimationTransitionDisabled(const nodegraph::GraphReadView& view,
                                 const AnimationGraphCatalog& catalog, Guid graph,
                                 Span<const Guid> transitions, bool isDisabled,
                                 Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
