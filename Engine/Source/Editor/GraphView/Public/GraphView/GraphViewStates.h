#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <GraphView/GraphViewTransform.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 그래프별 보기 상태 표다(Docs/Design/NodeGraph 11.4절 NG5a — 하위 그래프를 오가도 그래프마다 보던
// 자리·배율이 남는다). 그래프 id마다 변환과 들어올 때의 부모 그래프를 둔다. 지금 그래프가 문서에서
// 사라지면(접기 undo 등 GraphRemoved) 남아 있는 가장 가까운 부모, 없으면 주 그래프로 돌아간다.
// 디스크 저장은 북마크와 함께 NG6이다. 소유 스레드 전용이다.
//
// 사용 예(하위 그래프로 들어가기):
//   (void)states.Store(current, canvasView);
//   auto next = states.Find(child);          // 비면 처음 — 전체 보기
//   (void)states.SetParent(child, current);
class ROCKS_GRAPHVIEW_API GraphViewStates {
public:
    explicit GraphViewStates(Allocator& allocator) noexcept;

    // graph의 변환을 둔다(없으면 더한다). 오류: 할당 실패 OutOfMemory.
    Result<void> Store(Guid graph, const GraphViewTransform& view) noexcept;
    // graph의 저장한 변환이다(없으면 비어 있다).
    Optional<GraphViewTransform> Find(Guid graph) const noexcept;

    // graph에 들어온 부모 그래프를 둔다(없으면 변환 없이 더한다). 오류: 할당 실패 OutOfMemory.
    Result<void> SetParent(Guid graph, Guid parent) noexcept;

    // current가 document에 있으면 current, 없으면 기록한 부모를 따라 올라가 처음 있는 그래프,
    // 그것도 없으면 주 그래프다(주 그래프도 없으면 빈 id).
    Guid Resolve(const nodegraph::GraphDocument& document, Guid current) const noexcept;

    void Remove(Guid graph) noexcept;
    void Clear() noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        Guid graph;
        Guid parent;
        GraphViewTransform view;
        bool hasView = false;
    };

    Entry* FindEntry(Guid graph) noexcept;
    const Entry* FindEntry(Guid graph) const noexcept;
    Result<Entry*> FindOrAdd(Guid graph) noexcept;

    Array<Entry> entries_;
};

} // namespace rocks::editor
