#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeNameCheck.h>

// 사람이 노드에 붙인 이름을 읽고 고친다(Docs/Design/NodeGraph 11.4.21절 GD-V160). 무엇이 이름이고
// 어떤 이름이 바른지는 도메인이 정한다(GraphSchema::ReadNodeName, BuildNodeRename). 제목
// (GraphNodeTitle.h)은 화면에 보이는 글이고, 이름과 다를 수 있다: 제목 "Save Pose 'Base'", 이름
// "Base".
//
// 사용 예(이름 칸의 확정):
//   GraphCommandList list(allocator);
//   auto check = BuildGraphNodeRename(view, graph, node, typed, allocator, list);
//   if (check && check.Value().IsValid() && list.Size() != 0) {
//       model.Execute(list, title);
//   }
namespace rocks::nodegraph {

class GraphCommandList;
class GraphReadView;
struct GraphNode;

// node의 이름을 out에 쓴다(먼저 비운다). 고칠 수 있는 이름이 없으면 거짓이다. 등록하지 않은
// 종류에는 없다. node는 view의 문서에 있는 노드다. allocator는 임시 할당이다. 오류: 할당 실패.
ROCKS_NODEGRAPH_API Result<bool> ReadGraphNodeName(const GraphReadView& view, const GraphNode& node,
                                                   Allocator& allocator, String& out) noexcept;

// graph의 node를 name으로 고치는 명령을 out 끝에 더한다. 그 이름을 가리키는 다른 노드를 고치는
// 명령도 들어간다. name의 앞뒤 빈칸은 자른다. 지금 이름과 글자까지 같으면 바른 이름이고 명령이
// 없다. 이름에 문제가 있으면 out은 그대로다. allocator는 임시 할당이다.
//
// 오류: 그래프나 노드가 없으면 NotFound, 고칠 수 있는 이름이 없으면 Unsupported, 속성 Record의
// 오류, 할당 실패. 실패하면 out에 쓰다 만 명령이 남을 수 있다(부르는 쪽이 버린다).
ROCKS_NODEGRAPH_API Result<NodeNameCheck>
BuildGraphNodeRename(const GraphReadView& view, Guid graph, Guid node, StringView name,
                     Allocator& allocator, GraphCommandList& out) noexcept;

} // namespace rocks::nodegraph
