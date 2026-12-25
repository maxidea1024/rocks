#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>

// 노드 제목이다. 그래프 화면의 노드와 진단 목록이 같은 이름을 보이게 함께 쓴다.
//
// 사용 예(진단이 난 노드의 이름):
//   String title(allocator);
//   if (auto read = ReadGraphNodeTitle(registry, document.domain, node, allocator, title); !read) {
//       return read;
//   }
namespace rocks::nodegraph {

class NodeTypeRegistry;
struct GraphNode;

// node의 제목을 out에 쓴다(먼저 비운다). 도메인이 정한 제목(GraphSchema::DescribeNodeTitle), 종류의
// 메뉴 이름, 종류의 저장 이름 순서로 처음 있는 것이다. 등록하지 않은 종류는 저장 이름이다.
// allocator는 임시 할당이다. 오류: 할당 실패, pool에 없는 종류 이름.
ROCKS_NODEGRAPH_API Result<void> ReadGraphNodeTitle(const NodeTypeRegistry& registry, Name domain,
                                                    const GraphNode& node, Allocator& allocator,
                                                    String& out) noexcept;

} // namespace rocks::nodegraph
