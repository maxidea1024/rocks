#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <GraphView/GraphNodeMark.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 표시 아이콘의 한 변이다(그래프 단위 — UE SPoseWatchOverlay의 16 px 아이콘).
inline constexpr float GraphNodeMarkSize = 16.0f;

// 표시 하나다. corner는 표시의 가운데이고 노드의 왼쪽 위 모서리다(그래프 좌표).
struct GraphPlacedNodeMark {
    Guid node;
    GraphNodeMark mark;
    Vec2 corner{};

    friend bool operator==(const GraphPlacedNodeMark&,
                           const GraphPlacedNodeMark&) noexcept = default;
};

// 노드의 표시를 그리는 층이다(Docs/Design/NodeGraph 11.4.25절 GD-V184 — 활동의 글 위, 덧층 아래).
// 그리기만 한다. 누름과 hover는 캔버스가 HitMark로 찾아 처리한다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphNodeMarkLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphNodeMarkLayer, Element)

public:
    explicit GraphNodeMarkLayer(Allocator& allocator) noexcept;

    // 다음 Commit이 그릴 표시다. 부른 쪽이 비우고 그리는 차례로 채운다.
    Array<GraphPlacedNodeMark>& Placements() noexcept {
        return next_;
    }

    // Placements를 그릴 것으로 삼는다. 앞의 것과 같으면 다시 그리지 않는다.
    void Commit(const GraphViewTransform& view) noexcept;
    void Clear() noexcept;

    // 마지막 Commit의 표시다(그리는 차례).
    Span<const GraphPlacedNodeMark> Marks() const noexcept {
        return marks_.View();
    }

    // 패널 점 위의 맨 앞 표시의 노드다. 없으면 비었다.
    Optional<Guid> HitMark(Vec2 panelPoint) const noexcept;
    // node의 표시가 놓인 상자(패널 좌표)다. 없으면 비었다.
    Optional<Box2<float>> MarkBounds(Guid node) const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Box2<float> BoundsOf(const GraphPlacedNodeMark& mark) const noexcept;

    Array<GraphPlacedNodeMark> marks_;
    Array<GraphPlacedNodeMark> next_;
    GraphViewTransform view_;
};

} // namespace rocks::editor
