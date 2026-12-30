#pragma once

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <NodeGraph/GraphDocument.h>

// 그래프 하나의 노드 배치 조회다(캔버스 몸짓·정리 명령 공용).
namespace rocks::editor {

// graph의 배치다(없으면 null). layout이 살아 있고 바뀌지 않는 동안만 쓴다.
inline const nodegraph::GraphLayout* FindGraphLayout(const nodegraph::GraphDocumentLayout& layout,
                                                     Guid graph) noexcept {
    for (const nodegraph::GraphLayout& candidate : layout.graphs) {
        if (candidate.graph == graph) {
            return &candidate;
        }
    }

    return nullptr;
}

// graph의 노드 배치를 노드 id로 찾는 표를 만든다(배치 목록 한 번 훑기 — 찾는 노드 수와 무관하게
// O(N)). 표의 포인터는 layout이 살아 있고 바뀌지 않는 동안만 쓴다(읽기 핸들을 쥔 동안).
//
// 사용 예:
//   HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator);
//   if (auto built = BuildNodeLayoutLookup(read.Layout(), graph, layouts); !built) {
//       return built;
//   }
//
// 인자: graph가 layout에 없으면 표는 비고 성공이다. 오류: 할당 실패(out은 일부만 찰 수 있다).
inline Result<void>
BuildNodeLayoutLookup(const nodegraph::GraphDocumentLayout& layout, Guid graph,
                      HashMap<Guid, const nodegraph::NodeLayout*>& out) noexcept {
    out.Clear();
    const nodegraph::GraphLayout* found = FindGraphLayout(layout, graph);
    if (found == nullptr) {
        return Result<void>::Success();
    }

    if (auto reserved = out.Reserve(found->nodes.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::NodeLayout& node : found->nodes) {
        if (auto inserted = out.Insert(Guid(node.node), &node); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
