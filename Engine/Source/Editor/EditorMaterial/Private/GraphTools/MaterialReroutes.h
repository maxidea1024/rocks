#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::nodegraph {

class GraphCommandList;
class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct MaterialGraphEditContext;

// 이름 있는 재경유를 만들고 푸는 명령이다(Docs/Design/MaterialEditor 13.4절).

// 문서 안의 노드 자리다.
struct MaterialNodePlace {
    Guid graph{};
    Guid node{};
};

// declaration 선언의 사용 노드를 모든 그래프에서 모은다(먼저 비운다). 오류: 할당 실패, 속성 Record
// 오류.
Result<void> CollectRerouteUsages(const nodegraph::GraphReadView& view, Guid declaration,
                                  Allocator& allocator, Array<MaterialNodePlace>& out) noexcept;

// graph의 node(선언이나 사용)가 가리키는 선언의 자리다. 선언을 잃었거나 재경유가 아니면 두 id가
// 모두 0이다. 오류: 할당 실패, 속성 Record 오류.
Result<MaterialNodePlace> FindRerouteDeclaration(const nodegraph::GraphReadView& view, Guid graph,
                                                 Guid node, Allocator& allocator) noexcept;

// 재경유 reroute를 선언 하나와, 나가던 연결마다 사용 하나로 바꾼다(UE
// OnConvertRerouteToNamedReroute). 새 선언의 id를 준다.
//
// 사용 예:
//   auto declaration = BuildNamedReroute(context, node, commands);
//   if (declaration && model.Execute(commands, title).IsSuccess()) { 선언을 고른다 }
//
// 오류: 노드가 없거나 재경유가 아님 NotFound, 할당 실패.
Result<Guid> BuildNamedReroute(const MaterialGraphEditContext& context, Guid reroute,
                               nodegraph::GraphCommandList& commands) noexcept;

// 선언이나 사용 노드 node의 선언과 모든 사용을 재경유 하나로 바꾼다(UE
// OnConvertNamedRerouteToReroute). 새 재경유의 id를 준다. 오류: 선언이 없음 NotFound, 선언과 사용이
// context의 그래프 밖에도 있음 Unsupported, 할당 실패.
Result<Guid> BuildPlainReroute(const MaterialGraphEditContext& context, Guid node,
                               nodegraph::GraphCommandList& commands) noexcept;

// declaration의 사용 노드 하나를 만든다(UE OnCreateRerouteUsageFromDeclaration). 새 노드의 id를
// 준다. 오류: 선언이 아님 NotFound, 할당 실패.
Result<Guid> BuildRerouteUsage(const MaterialGraphEditContext& context, Guid declaration,
                               nodegraph::GraphCommandList& commands) noexcept;

} // namespace rocks::editor
