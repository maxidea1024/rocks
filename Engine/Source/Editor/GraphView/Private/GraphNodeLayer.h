#pragma once

#include "GraphNodeBoundsSink.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphViewTransform.h>
#include <SpatialIndex/BoundsGrid2.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 캔버스의 노드 층이다(Docs/Design/NodeGraph 11.4절 NG5b GD-V17). 노드 Element를 그래프 노드
// 순서(id 순)대로 쥐고, 자식 geometry를 배율 zoom·이동 (위치 − viewOffset) × zoom으로 놓는다(측정은
// 확대와 무관 — GD-V6). 패널 밖 노드는 배치·그리기·적중 순회에서 뺀다. 그리기 순서는 선택되지 않은
// 노드(그래프 순서) 다음 선택 노드(그래프 순서)다(NG5c — UE SGraphPanel 291–316행). 연결 노드는 그
// 뒤에 같은 순서로 온다(11.4.23절 GD-V169 — 고른 노드보다도 앞에 보인다). 선택되지 않은
// 노드의 그림자는 자식보다 먼저 이 층이 그린다(뒤 노드 그림자가 앞 노드 본문을 덮지 않게 — 선택
// 노드는 자기 그림자를 그린다).
//
// 노드가 그리는 상자를 2D 격자에 둔다(11.4.16절 GD-V133 — 그래프 좌표라 보기를 옮겨도 그대로다).
// 화면에 걸친 노드, 점 아래 노드, 사각형에 걸친 노드를 격자에서 찾으므로 비용이 문서 크기에
// 비례하지 않는다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphNodeLayer final : public ui::Element, private GraphNodeBoundsSink {
    ROCKS_UI_ELEMENT(GraphNodeLayer, Element)

public:
    explicit GraphNodeLayer(Allocator& allocator) noexcept;
    ~GraphNodeLayer() noexcept override;

    // 노드를 id 순 자리에 넣는다(id는 층에 아직 없어야 한다). 오류: 이미 있는 id면 AlreadyExists,
    // 할당 실패(층은 그대로다).
    Result<void> InsertNode(Guid id, const SharedPtr<GraphNodeElement>& node) noexcept;
    // 노드를 뺀다(없는 id면 아무것도 하지 않는다).
    void RemoveNode(Guid id) noexcept;
    void ClearNodes() noexcept;

    usize NodeCount() const noexcept {
        return ChildCount();
    }

    GraphNodeElement* NodeAt(usize index) const noexcept;

    // 보기를 바꾼다. 상세 등급은 배치가 화면에 걸친 노드에만 준다. 값 편집기는 초점을 받을 수 있어
    // 모든 노드에서 보이거나 숨긴다(GD-V135).
    void SetView(const GraphViewTransform& view) noexcept;
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;

    // index번째 노드를 그리기 순서로 센다(위의 순서 — 범위 밖이면 null).
    // 층 전체를 훑는다(시험·진단).
    GraphNodeElement* NodeInPaintOrder(usize index) const noexcept;

    // 측정한 상자가 그래프 좌표 point를 담은 노드 가운데 맨 위(그리기 순서의 마지막)다. 없으면
    // null이다. skipLinks면 연결 노드를 지나친다.
    GraphNodeElement* TopNodeAt(Vec2 point, bool skipLinks) const noexcept;

    // 측정한 상자가 area(그래프 좌표)와 겹치는 노드의 id를 그래프 순서로 담는다. 측정하지 않은
    // 노드는 뺀다. out은 비우고 채운다. 오류: 할당 실패.
    Result<void> CollectNodes(const Box2<float>& area, Array<Guid>& out) const noexcept;

    // 지난번 부른 뒤로 자리나 크기가 바뀐 노드마다 visitor(Guid)를 한 번 부르고 잊는다. visitor는
    // 노드를 바꾸지 않는다.
    template <typename Visitor>
    void DrainChanged(Visitor&& visitor) noexcept {
        if (changedLost_) {
            for (usize key = 0; key < slots_.SlotCount(); ++key) {
                DrainSlot(key, visitor);
            }
        } else {
            for (const uint32 key : changed_) {
                DrainSlot(key, visitor);
            }
        }

        changed_.Clear();
        changedLost_ = false;
    }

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
    // 노드 하나와 격자의 자리다. 이 배열의 번호가 노드에 주는 key다.
    struct NodeSlot {
        SharedPtr<GraphNodeElement> node;
        Guid id;
        // 격자에 없으면(자리가 유한하지 않음) 비었다. 그런 노드는 그리지 않는다.
        spatial::BoundsGridHandle bounds;
        // DrainChanged가 아직 주지 않은 변경이 있다.
        bool changed = false;
    };

    // 자식 하나의 id와 key다.
    struct OrderedNode {
        Guid id;
        uint32 key = 0;
    };

    // 이번 배치에서 놓을 노드 하나다.
    struct ShownNode {
        Guid id;
        uint32 key = 0;
        // 그리기 순서의 앞자리다(작으면 먼저 그린다). 같으면 id 순이다.
        uint8 rank = 0;
    };

    template <typename Visitor>
    void DrainSlot(usize key, Visitor& visitor) noexcept {
        NodeSlot* slot = key < slots_.SlotCount() ? slots_.FindAt(key) : nullptr;
        if (slot != nullptr && slot->changed) {
            slot->changed = false;
            visitor(slot->id);
        }
    }

    void NoteNodeBounds(uint32 key) noexcept override;
    // 격자의 상자를 노드에 맞춘다. 오류: 할당 실패(격자는 옛 상자 그대로다).
    Result<void> UpdateBounds(uint32 key) noexcept;
    // 격자 갱신이 실패했으면 모든 노드의 상자를 다시 맞춘다. 오류: 할당 실패.
    Result<void> RepairBounds() noexcept;
    // 화면에 걸친 노드를 그리기 순서로 shown_에 담는다. 오류: 할당 실패.
    Result<void> CollectShown(Vec2 panelSize) noexcept;
    // id가 들어갈(또는 있는) 자식 자리다.
    usize OrderOf(Guid id) const noexcept;
    void DropVisible(const ui::Element& node) noexcept;
    // 지금 배율이 값 편집기를 보이는지다.
    bool EditorsShown() const noexcept;

    SlotArray<NodeSlot> slots_;
    // 자식과 같은 순서다(넣을 자리를 이진 탐색으로 찾는다).
    Array<OrderedNode> order_;
    spatial::BoundsGrid2 grid_;
    Array<ShownNode> shown_;
    Array<uint32> changed_;
    Array<SharedPtr<ui::Element>> visible_;
    Array<SharedPtr<ui::Element>> nextVisible_;
    GraphViewTransform view_;
    GraphNodeStyle style_;
    // 격자에 넣지 못한 변경이 있다(다음 배치가 다시 넣는다).
    bool boundsStale_ = false;
    // changed_에 담지 못한 변경이 있다(DrainChanged가 표지를 모두 훑는다).
    bool changedLost_ = false;
};

} // namespace rocks::editor
