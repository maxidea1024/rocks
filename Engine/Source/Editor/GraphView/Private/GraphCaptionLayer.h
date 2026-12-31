#pragma once

#include "GraphCaptionElement.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 글을 둘 노드 하나다. 자리는 그래프 좌표다.
struct GraphCaptionPlacement {
    Guid node;
    uint32 caption = 0;
    float level = 0.0f;
    float opacity = 1.0f;
    // 글 상자의 아래 가운데다.
    Vec2 anchor{};
};

// 활동의 글의 층이다(Docs/Design/NodeGraph 11.4.24절 GD-V179 — 노드 층 위, 덧층 아래). 글이
// 바뀌어도 노드를 다시 재거나 선을 다시 놓지 않게 노드 밖에 둔다. 캔버스가 화면 둘레의 노드와
// 자리를 주고, 이 층은 글을 짓고 화면에 걸친 것만 그린다. 쓰지 않는 글 Element는 다음 노드가 다시
// 쓴다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphCaptionLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphCaptionLayer, Element)

public:
    GraphCaptionLayer(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 글을 모두 버린다(그래프나 처리기가 바뀔 때 — 같은 번호가 다른 글일 수 있다).
    void ClearCaptions() noexcept;
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;
    void SetView(const GraphViewTransform& view) noexcept;

    // 다음 Place가 준비할 노드다. 부른 쪽이 비우고 채운다.
    Array<GraphCaptionPlacement>& Placements() noexcept {
        return placements_;
    }

    // Placements의 글을 준비한다. 번호가 바뀐 노드만 source에 묻는다. 다음 Arrange가 놓는다. 글
    // 하나를 짓지 못하면 Warning을 남기고 그 글만 뺀다. 오류: 할당 실패.
    Result<void> Place(const GraphNodeActivitySource& source, float layoutScale) noexcept;
    // 마지막 Place가 준비한 노드의 글을 배치 앞에서 바꾼다. 배치 안에서 바꾸면 다음 프레임에 한 번
    // 더 재고 놓는다. 준비하지 않은 노드면 아무것도 하지 않는다(다음 Place가 묻는다).
    void RefreshCaption(Guid node, uint32 caption, const GraphNodeActivitySource& source) noexcept;
    // 준비한 글의 세기와 투명도만 바꾼다. 없는 노드면 아무것도 하지 않는다.
    void SetLook(Guid node, float level, float opacity) noexcept;

    // node의 글 가운데 마지막 배치에서 그린 것이다. 없으면 null이다.
    const GraphCaptionElement* FindShown(Guid node) const noexcept;

    usize ShownCount() const noexcept {
        return visible_.Size();
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    Span<const SharedPtr<ui::Element>> PaintChildren() const noexcept override;

private:
    struct Entry {
        Guid node;
        uint32 caption = 0;
        Vec2 anchor{};
        SharedPtr<GraphCaptionElement> element;
        // 이번에 준비한 노드의 것이다. 아니면 다른 노드가 다시 쓸 수 있다.
        bool isUsed = false;
        // 글이 들어 있다. 짓지 못한 번호면 거짓이고, 번호가 바뀔 때까지 다시 묻지 않는다.
        bool isReady = false;
    };

    // node의 항목을 찾거나, 쓰지 않는 것을 넘기거나, 새로 만든다. 오류: 할당 실패.
    Result<usize> Acquire(Guid node, usize& nextFree) noexcept;
    Result<void> MakeEllipsis() noexcept;
    void BindCaption(Entry& entry, uint32 caption, const GraphNodeActivitySource& source) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> ellipsis_;
    Array<GraphCaptionPlacement> placements_;
    Array<Entry> entries_;
    HashMap<Guid, usize> lookup_;
    // 그릴 차례(노드의 차례)로 담은 entries_의 번호다.
    Array<usize> order_;
    Array<SharedPtr<ui::Element>> visible_;
    Array<SharedPtr<ui::Element>> nextVisible_;
    GraphViewTransform view_;
    GraphNodeStyle style_;
};

} // namespace rocks::editor
