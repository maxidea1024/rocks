#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

// 노드 제목이다. 그래프 화면의 노드와 진단 목록이 같은 이름을 보이게 함께 쓴다.
//
// 사용 예(진단이 난 노드의 이름):
//   GraphNodeTitle title(allocator);
//   if (auto read = ReadGraphNodeTitle(view, node, allocator, title); !read) {
//       return read;
//   }
//   Show(title.name.View());
namespace rocks::nodegraph {

class GraphReadView;
struct GraphNode;

// 제목 하나다(UE UEdGraphNode::GetNodeTitle의 첫 줄과 나머지 줄).
struct GraphNodeTitle {
    explicit GraphNodeTitle(Allocator& allocator) noexcept : name(allocator), details(allocator) {
    }

    void Clear() noexcept {
        name.Clear();
        details.Clear();
    }

    // 이름 줄이다. 찾기 결과, 진단, 메뉴는 이 줄만 쓴다.
    String name;
    // 이름 아래의 설명 줄이다(줄은 '\n'으로 나눈다, 비면 없음). 그래프 화면만 보인다.
    String details;
};

// node의 제목을 out에 쓴다(먼저 비운다). 이름 줄은 도메인이 정한 이름
// (GraphSchema::DescribeNodeTitle), 종류의 메뉴 이름, 종류의 저장 이름 순서로 처음 있는 것이다.
// 등록하지 않은 종류는 저장 이름이다. 도메인이 정한 이름이 여러 줄이면 둘째 줄부터 설명 줄 앞에
// 붙인다. node는 view의 문서에 있는 노드다. allocator는 임시 할당이다. 오류: 할당 실패, pool에 없는
// 종류 이름.
ROCKS_NODEGRAPH_API Result<void> ReadGraphNodeTitle(const GraphReadView& view,
                                                    const GraphNode& node, Allocator& allocator,
                                                    GraphNodeTitle& out) noexcept;

} // namespace rocks::nodegraph
