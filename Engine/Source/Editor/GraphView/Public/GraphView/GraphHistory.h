#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphViewTransform.h>

namespace rocks::nodegraph {

struct GraphDocument;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 지나온 길에 두는 항목의 최대 수다(UE FTabInfo::MaxHistoryEntries).
inline constexpr usize MaxGraphHistoryEntries = 300;

// 지나온 길의 한 자리다.
struct GraphHistoryEntry {
    Guid graph;
    // 이 자리를 떠날 때의 보기다. 맞추기 전에 떠났으면 비었다.
    Optional<GraphViewTransform> view;
};

// 지나온 길을 따라갈 방향이다.
enum class GraphHistoryDirection : uint8 {
    Back,
    Forward
};

// 지나온 그래프의 목록이다(Docs/Design/NodeGraph 11.4.20절 GD-V154 — UE FTabInfo의 history). 자료만
// 갖고 캔버스를 모른다. 창에서는 GraphNavigator가 쥔다.
//
// 뒤로 간 상태에서 새 그래프를 열면 앞쪽 항목을 버린다. 문서에서 사라진 그래프의 항목은 남겨 두고
// 건너뛴다. 실행 취소로 돌아오면 다시 갈 수 있다.
//
// 사용 예:
//   GraphHistory history(allocator);
//   (void)history.Open(mainGraph);
//   history.StoreView(mainGraph, canvas.View());
//   (void)history.Open(machine);
//   if (const Optional<usize> at = history.Find(document, GraphHistoryDirection::Back)) {
//       history.MoveTo(*at);
//       Show(history.Current()->graph);
//   }
//
// 스레드: 소유 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphHistory final {
public:
    explicit GraphHistory(Allocator& allocator) noexcept;

    // graph를 새 자리로 더하고 거기로 간다. 앞쪽 항목은 버린다. 지금 자리와 같은 그래프면 하는
    // 일이 없다. MaxGraphHistoryEntries를 넘으면 가장 오래된 것을 버린다. 오류: 할당 실패(앞의
    // 목록은 그대로다).
    Result<void> Open(Guid graph) noexcept;
    // 지금 자리의 보기를 적는다. 지금 자리가 graph가 아니면 하는 일이 없다.
    void StoreView(Guid graph, const GraphViewTransform& view) noexcept;
    // 지금 자리의 그래프를 바꾼다(보던 그래프가 사라져 다른 그래프로 돌아갔다). 비었으면 더한다.
    // 오류: 할당 실패.
    Result<void> ReplaceCurrent(Guid graph) noexcept;

    // direction 쪽으로 갈 수 있는 가장 가까운 자리다. document에 없는 그래프와 지금과 같은 그래프는
    // 건너뛴다. 없으면 비었다.
    Optional<usize> Find(const nodegraph::GraphDocument& document,
                         GraphHistoryDirection direction) const noexcept;
    // direction 쪽으로 갈 수 있는 자리를 가까운 것부터 out에 담는다(out을 먼저 비운다). 이어진 같은
    // 그래프는 한 번이다. 오류: 할당 실패.
    Result<void> Collect(const nodegraph::GraphDocument& document, GraphHistoryDirection direction,
                         Array<usize>& out) const noexcept;
    // at번째 자리로 간다. 범위 밖이면 거짓이다.
    bool MoveTo(usize at) noexcept;
    void Clear() noexcept;

    // 지금 자리다. 비었으면 nullptr이다. 다음 변경까지 유효하다.
    const GraphHistoryEntry* Current() const noexcept;
    Span<const GraphHistoryEntry> Entries() const noexcept;

    // 지금 자리의 번호다(비었으면 0).
    usize CurrentIndex() const noexcept {
        return current_;
    }

private:
    // from에서 direction 쪽의 다음 자리다. document에 없거나 graph와 같은 자리는 건너뛴다.
    Optional<usize> Next(const nodegraph::GraphDocument& document, GraphHistoryDirection direction,
                         usize from, Guid graph) const noexcept;

    Array<GraphHistoryEntry> entries_;
    usize current_ = 0;
};

} // namespace rocks::editor
