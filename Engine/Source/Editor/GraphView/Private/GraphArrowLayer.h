#pragma once

#include "GraphHoverFade.h"
#include "GraphLinkPlacement.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Color.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 화살표 하나다(Docs/Design/NodeGraph 11.4.23절 GD-V170). 자리는 모두 그래프 좌표다.
struct GraphArrowEntry {
    explicit GraphArrowEntry(Allocator& allocator) noexcept : links(allocator) {
    }

    Guid from;
    Guid to;
    // 화살표 위의 연결 노드다(PlaceGraphLinks가 차례대로 줄 세운다). 비었으면 연결 노드 없는 간선의
    // 화살표다.
    Array<GraphPlacedLink> links;
    GraphArrowPath path;
    GraphArrowShape shape;
    // 두 끝 노드의 상자를 알아 자리를 정했다. 아니면 그리지 않는다.
    bool placed = false;
    // 연결 노드가 모두 반투명하다.
    bool translucent = false;
    // 두 끝 가운데 하나라도 흐리다.
    bool faded = false;
    // 올리거나 고른 것에 닿아 강조색이다.
    bool lit = false;
    // 올린 것의 화살표다. 어둡게 하지 않는다.
    bool emphasized = false;
    // 도는 연결 노드 가운데 가장 큰 세기다(11.4.24절 GD-V181). 도는 것이 없으면 0이다.
    float activity = 0.0f;
    // 마지막 그리기의 색이다(시험). 그리지 않았으면 비었다.
    mutable Optional<LinearColor> painted;
};

// 화살표 선의 두께다(화면 단위 — 배율과 상관없이 같다).
inline constexpr float GraphArrowThickness = 1.5f;
// 화살표의 끝을 잡을 수 있는 거리이고 손잡이의 반지름이다(그래프 좌표 — UE relink 손잡이).
inline constexpr float GraphArrowGrabRadius = 10.0f;

// 테두리 노드 사이의 화살표를 그리는 층이다(연결선 층의 위, 노드 층의 아래). 캔버스가 묶음과 자리와
// 강조를 정하고 이 층은 그리기만 한다. 적중하지 않는다.
//
// 화살표는 격자에 두지 않고 그릴 때 한 번 훑는다. 상태 기계의 전이는 많아야 수백 개다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphArrowLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphArrowLayer, Element)

public:
    explicit GraphArrowLayer(Allocator& allocator) noexcept;
    ~GraphArrowLayer() noexcept override;

    // 화살표를 모두 지운다. 강조 대상은 남는다.
    void ClearArrows() noexcept;
    // from에서 to로 가는 화살표에 연결 노드를 하나 더한다(없으면 화살표를 만든다). 오류: 할당 실패
    // (일부가 남을 수 있다 — 부른 쪽이 비운다).
    Result<void> AddLink(Guid from, Guid to, const GraphPlacedLink& link,
                         bool translucent) noexcept;
    // 연결 노드 없는 간선의 화살표를 둔다. 같은 두 노드 사이에는 하나뿐이다. 오류는 AddLink와 같다.
    Result<void> AddEdge(Guid from, Guid to) noexcept;

    Span<GraphArrowEntry> Arrows() noexcept {
        return arrows_.View();
    }

    Span<const GraphArrowEntry> Arrows() const noexcept {
        return arrows_.View();
    }

    // from에서 to로 가는 화살표다(linked는 연결 노드가 있는 것). 없으면 null이다.
    const GraphArrowEntry* FindArrow(Guid from, Guid to, bool linked) const noexcept;

    void SetView(const GraphViewTransform& view) noexcept;
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;

    // 강조 대상(올린 노드)을 정한다. 비면 아무것도 어둡게 하지 않는다. 같은 대상이면 시간을 다시
    // 재지 않는다. darkFraction은 다른 화살표를 어둡게 할 비율이다. 화살표마다의 표시(lit,
    // emphasized)는 부른 쪽이 먼저 맞춘다.
    void SetEmphasis(const Optional<Guid>& target, bool immediate, float darkFraction) noexcept;

    // 잇는 중의 화살표를 바꾼다(빈 목록이면 지운다). 오류: 할당 실패(앞 것은 지운 채다).
    Result<void> SetPreviews(Span<const GraphArrowPath> paths) noexcept;

    Span<const GraphArrowPath> Previews() const noexcept {
        return previews_.View();
    }

    // 다시 잇는 손잡이를 보일 끝이다(비면 없다). 그 화살표가 사라졌으면 그리지 않는다.
    void SetHandle(const Optional<GraphArrowEnd>& end) noexcept;

    const Optional<GraphArrowEnd>& Handle() const noexcept {
        return handle_;
    }

    // 자리를 다시 계산한 화살표 수의 누계다(시험·진단). 캔버스가 센다.
    uint64 placeCount = 0;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    struct ArrowKey {
        Guid from;
        Guid to;
        bool linked = false;
    };

    struct ArrowKeyHash {
        uint64 operator()(const ArrowKey& key) const noexcept {
            return HashCombine(HashCombine(Hash<Guid>{}(key.from), Hash<Guid>{}(key.to)),
                               key.linked ? uint64{1} : uint64{0});
        }
    };

    struct ArrowKeyEqual {
        bool operator()(const ArrowKey& left, const ArrowKey& right) const noexcept {
            return left.from == right.from && left.to == right.to && left.linked == right.linked;
        }
    };

    // 있으면 찾고 없으면 만든다. 오류: 할당 실패.
    Result<GraphArrowEntry*> FindOrAdd(const ArrowKey& key) noexcept;
    Result<void> PaintArrow(ui::PaintList& list, int32 layer, const GraphArrowShape& shape,
                            Vec2 direction, LinearColor color) const noexcept;

    Result<void> PaintHandle(ui::PaintList& list, int32 layer) const noexcept;

    Allocator& allocator_;
    Array<GraphArrowEntry> arrows_;
    // (출발, 도착, 연결 노드가 있는가) → arrows_의 번호다.
    HashMap<ArrowKey, usize, ArrowKeyHash, ArrowKeyEqual> lookup_;
    Array<GraphArrowPath> previews_;
    Optional<GraphArrowEnd> handle_;
    GraphViewTransform view_;
    GraphNodeStyle style_;
    Optional<Guid> emphasis_;
    float darkFraction_ = 0.0f;
    GraphHoverFade fade_;
};

} // namespace rocks::editor
