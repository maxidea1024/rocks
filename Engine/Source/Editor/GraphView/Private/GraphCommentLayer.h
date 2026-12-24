#pragma once

#include "GraphCommentElement.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 캔버스의 주석 층이다(Docs/Design/NodeGraph 11.4.12절 GD-V90 — 격자 위, 연결선 아래). 주석
// Element를 문서 순서대로 쥐고, 그리기는 넓은 것부터다(안에 든 상자가 위에 온다). 패널 밖 주석은
// 그리지 않는다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphCommentLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphCommentLayer, Element)

public:
    GraphCommentLayer(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 주석을 문서 목록에 맞춘다. 같은 id의 Element는 다시 쓰고, 없어진 것은 뗀다. 오류: 할당·셰이핑
    // 실패(그 주석만 제목이 없거나 빠지고 나머지는 맞는다 — 첫 오류를 돌려준다).
    Result<void> Sync(Span<const nodegraph::CommentBox> comments,
                      const GraphNodeStyle& style) noexcept;
    void ClearComments() noexcept;

    usize CommentCount() const noexcept {
        return ChildCount();
    }

    // 문서 순서 index번째 주석이다(범위 밖이면 null).
    GraphCommentElement* CommentAt(usize index) const noexcept;
    GraphCommentElement* Find(Guid comment) const noexcept;
    // 그리는 순서 index번째 주석이다(아래부터 — 적중은 이 역순, 범위 밖이면 null).
    GraphCommentElement* CommentInPaintOrder(usize index) const noexcept;

    void SetView(const GraphViewTransform& view) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    Span<const SharedPtr<ui::Element>> PaintChildren() const noexcept override;

private:
    // 그리는 순서를 다시 정한다(크기가 바뀌었거나 목록이 바뀐 뒤).
    Result<void> SortForPaint() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    // 그리는 순서의 자식 번호다.
    Array<usize> order_;
    // 마지막 배치에서 패널에 걸친 주석(그리는 순서)과 배치 중에 채우는 목록이다.
    Array<SharedPtr<ui::Element>> visible_;
    Array<SharedPtr<ui::Element>> nextVisible_;
    GraphViewTransform view_;
};

} // namespace rocks::editor
