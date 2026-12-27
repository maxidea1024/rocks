#pragma once

#include <Core/Guid.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

// 전이 노드 transition에 전이 그래프를 더하는 명령을 out 끝에 더한다(Docs/Design/AnimationGraph
// 17.4절). 새 그래프에는 결과와 두 상태의 자세가 있다. 전이의 mode가 Custom일 때 쓰므로, 화면은
// mode를 바꾸는 명령과 함께 실행한다. 다시 다른 mode로 바꿔도 그래프를 지울 필요는 없다.
//
// 사용 예:
//   nodegraph::GraphCommandList list(allocator);
//   if (auto made = AppendTransitionGraph(view, transition, ids, list); !made) { return made; }
//   auto patch = mutator.Execute(source, mutator.Revision(), list);
//
// 오류: 애니메이션 그래프의 전이 노드가 아님 NotFound, 이미 전이 그래프가 있음 AlreadyExists,
// ids와 out의 오류. 실패하면 out에 쓰다 만 명령이 남는다(부르는 쪽이 버린다).
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
AppendTransitionGraph(const nodegraph::GraphReadView& view, Guid transition,
                      nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
