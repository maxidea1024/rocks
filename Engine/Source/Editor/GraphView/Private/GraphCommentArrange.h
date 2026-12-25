#pragma once

#include "GraphCommentRules.h"

#include <Core/Containers/HashMap.h>

namespace rocks::editor {

// 정리 명령이 주석을 다루는 순수 규칙이다(Docs/Design/NodeGraph 11.4.12절 GD-V99). 캔버스가 부르고
// 시험이 직접 확인한다.

// 정렬·분배·쌓기에서 하나로 움직이는 것들이다. 주석은 안의 것을 데리고 움직인다.
struct GraphArrangeGroups {
    explicit GraphArrangeGroups(Allocator& allocator) noexcept
        : nodes(allocator), comments(allocator), followers(allocator) {
    }

    // 스스로 자리를 정하는 노드와 주석이다(받은 순서).
    Array<Guid> nodes;
    Array<Guid> comments;
    // 따라가는 노드·주석 → 데리고 가는 주석(comments 가운데 하나)이다.
    HashMap<Guid, Guid> followers;
};

// 고른 노드·주석을 함께 움직일 묶음으로 나눈다.
//
// - 고른 주석 안에 완전히 든 것은 고르지 않았어도 그 주석을 따라간다(CollectGraphCommentContents).
//   주석 둘에 함께 들었으면 넓은 쪽을 따라간다.
// - 고른 것이 모두 한 주석 안이면 그 주석은 두고 안에서 고른 것을 나눈다(주석째 marquee로 고른 뒤
//   안의 노드를 정렬하는 흔한 경우다).
//
// 인자: nodes·comments는 그래프에 있는 모든 상자다. out은 먼저 비운다. 오류: 할당 실패.
Result<void> GroupGraphArrangeItems(Span<const GraphBoxItem> nodes,
                                    Span<const GraphBoxItem> comments,
                                    const OrderedSet<Guid>& selectedNodes,
                                    const OrderedSet<Guid>& selectedComments,
                                    GraphArrangeGroups& out) noexcept;

// 자동 배치 뒤 주석 상자를 안의 노드에 다시 맞춘다. 노드를 하나라도 담은 주석은 네 변의 여백(담은
// 노드·주석을 감싼 상자까지의 거리)을 지킨다. 안쪽 주석부터 맞춰 바깥 주석이 늘 감싼다. 담은 것이
// 움직이지 않았거나 노드가 없는 주석은 그대로다.
//
// 인자: before와 after는 같은 노드를 같은 차례로 담는다(배치 전·후 상자). out은 바뀐 주석만
// comments 차례로 담는다(먼저 비운다). 오류: 두 목록의 크기가 다르면 InvalidArgument, 할당 실패.
Result<void> RefitGraphComments(Span<const GraphBoxItem> before, Span<const GraphBoxItem> after,
                                Span<const GraphBoxItem> comments,
                                Array<GraphBoxItem>& out) noexcept;

} // namespace rocks::editor
