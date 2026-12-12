#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 캔버스의 노드 층이다(Docs/Design/NodeGraph 11.4절 NG5b GD-V17). 노드 Element를 그래프 노드
// 순서대로 쥐고, 자식 geometry를 배율 zoom·이동 (위치 − viewOffset) × zoom으로 놓는다(측정은 확대와
// 무관 — GD-V6). 패널 밖 노드는 그리기·적중 순회에서만 뺀다(측정·배치 결과는 남는다). 그리기
// 순서는 선택되지 않은 노드(그래프 순서) 다음 선택 노드(그래프 순서)다(NG5c — UE SGraphPanel
// 291–316행). 선택되지 않은 노드의 그림자는 자식보다 먼저 이 층이 그린다(뒤 노드 그림자가 앞 노드
// 본문을 덮지 않게 — 선택 노드는 자기 그림자를 그린다).
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphNodeLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphNodeLayer, Element)

public:
    explicit GraphNodeLayer(Allocator& allocator) noexcept;

    // index 자리(그리기 순서)에 노드를 넣는다. 오류: 할당 실패.
    Result<void> InsertNode(usize index, const SharedPtr<GraphNodeElement>& node) noexcept;
    void RemoveNode(GraphNodeElement& node) noexcept;
    void ClearNodes() noexcept;

    usize NodeCount() const noexcept {
        return ChildCount();
    }

    GraphNodeElement* NodeAt(usize index) const noexcept;

    // 보기를 바꾼다(노드 상세 등급도 바꾼다).
    void SetView(const GraphViewTransform& view) noexcept;
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;

    // index번째 노드를 그리기 순서로 센다(선택되지 않은 노드 다음 선택 노드 — 범위 밖이면 null).
    // 적중은 이 역순이다.
    GraphNodeElement* NodeInPaintOrder(usize index) const noexcept;

    // 마지막 배치에서 그리고 적중하는 노드다(그리기 순서).
    Span<const SharedPtr<ui::Element>> VisibleNodes() const noexcept {
        return visible_.View();
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

protected:
    Span<const SharedPtr<ui::Element>> PaintChildren() const noexcept override;
    Span<const SharedPtr<ui::Element>> HitTestChildren() const noexcept override;

private:
    void DropVisible(const ui::Element& node) noexcept;

    Array<SharedPtr<ui::Element>> visible_;
    Array<SharedPtr<ui::Element>> nextVisible_;
    GraphViewTransform view_;
    GraphNodeStyle style_;
};

} // namespace rocks::editor
