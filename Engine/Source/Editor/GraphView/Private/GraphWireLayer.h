#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphPreviewWire.h>
#include <GraphView/GraphViewTransform.h>
#include <GraphView/GraphWireActivity.h>
#include <GraphView/GraphWireLook.h>
#include <GraphView/WirePainter.h>
#include <SpatialIndex/BoundsGrid2.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 연결선 표의 한 줄이다(캔버스가 동기화·배치에서 채운다).
struct GraphWireEntry {
    explicit GraphWireEntry(Allocator& allocator) noexcept : segments(allocator) {
    }

    nodegraph::GraphEdge edge;
    // 넣은 차례다(그리는 순서 — 11.4.16절 GD-V138).
    uint64 sequence = 0;
    // 강조 전 모양이다(끝 노드를 다시 채우면 다시 정한다). SetLook으로 바꾼다.
    GraphWireLook look;
    // 두 끝점(그래프 좌표)이다. placed는 두 끝 핀을 모두 찾았는지다.
    Vec2 graphStart{};
    Vec2 graphEnd{};
    // 두 끝점(패널 좌표)이다. visible은 곡선 상자가 패널과 겹치는지고, 그때만 두 값이 지금 보기의
    // 것이다.
    Vec2 start{};
    Vec2 end{};
    // 두 끝의 휘는 방향이다. 거꾸로 흐르는 재경유에 닿은 끝은 뒤집힌다(11.4.15절 GD-V123).
    nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output;
    nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input;
    bool placed = false;
    bool visible = false;
    // 끝점을 못 찾은 경고를 이미 남겼는지다(배치마다 되풀이하지 않는다).
    bool loggedMissing = false;
    // 격자의 자리다(끝점을 모르면 비었다).
    spatial::BoundsGridHandle bounds;
    // 자르기 선에 걸렸다(절반 투명하게 그린다 — 11.4.15절 GD-V128).
    bool sliced = false;
    // 마지막 그리기의 모양(강조 적용 뒤 — 진단·시험)과 선분 캐시다. paintedOnce는 한 번이라도
    // 그렸는지다(그리기 전 painted는 의미가 없다).
    GraphWireLook painted;
    bool paintedOnce = false;
    // 마지막 그리기의 띠에서 가장 센 크기다(띠가 없으면 0 — 시험).
    float paintedSignal = 0.0f;
    GraphWireSegments segments;
};

// 간선의 양 끝으로 연결선을 찾는 표의 키 규칙이다(순번은 보지 않는다 — SameGraphEdgeEnds).
struct GraphEdgeEndsHash {
    uint64 operator()(const nodegraph::GraphEdge& edge) const noexcept {
        const uint64 from = HashCombine(Hash<Guid>{}(edge.fromNode), Hash<Name>{}(edge.fromPin));
        const uint64 to = HashCombine(Hash<Guid>{}(edge.toNode), Hash<Name>{}(edge.toPin));
        return HashCombine(from, to);
    }
};

struct GraphEdgeEndsEqual {
    bool operator()(const nodegraph::GraphEdge& left,
                    const nodegraph::GraphEdge& right) const noexcept {
        return SameGraphEdgeEnds(left, right);
    }
};

// 자르기 선에 걸린 연결선의 알파 배율이다(UE).
inline constexpr float GraphSlicedWireAlpha = 0.5f;

// hover 강조 대상이다(UE ApplyHoverDeemphasis의 hover 집합 — 11.4절 GD-V15). pins 가운데 하나에
// 닿은 선이나 wire 하나를 강조한다. pins는 hover 핀·표시한 핀과 재경유를 거쳐 이어진 핀이고
// (11.4.15절 GD-V126·GD-V129), 연결이 있을 때만 넣는다. 둘 다 없으면 강조하지 않는다. pins는
// 부르는 동안만 빌린다.
struct GraphWireEmphasis {
    Span<const GraphPinRef> pins;
    Optional<nodegraph::GraphEdge> wire;
    // 기다림 없이 강조한다(핀을 표시한 동안). 이미 이렇게 강조하는 중이면 대상이 바뀌어도 fade를
    // 다시 시작하지 않는다.
    bool immediate = false;

    bool Empty() const noexcept {
        return pins.IsEmpty() && !wire;
    }
};

// 캔버스의 연결선 층이다(Docs/Design/NodeGraph 11.4절 NG5b2 GD-V17 — 노드 층 아래). 연결선 표를
// 쥐고 화면 안 선만 WirePainter로 그린다(패널 좌표 — 확대 변환 없음, GD-V6). 화면 안 선은 끝점의
// 그래프 좌표로 만든 2D 격자에서 찾는다(11.4.16절 GD-V136 — 보기를 옮겨도 격자는 그대로다). 적중은
// 캔버스가 한다(HitTestGraph — 이 층은 포인터를 받지 않는다). hover 강조 대상이 바뀌면 그 프레임
// 시각부터 fade를
// 다시 재고, fade가 끝날 때까지 프레임 타이머로 매 프레임 다시 그린다. 연결 drag 미리보기 선
// (NG5d GD-V27)은 표의 선 다음에 그린다(강조 없음).
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphWireLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphWireLayer, Element)

public:
    explicit GraphWireLayer(Allocator& allocator) noexcept;
    ~GraphWireLayer() noexcept override;

    void ClearWires() noexcept;
    // 선 하나를 더한다(이미 있으면 그대로). 끝점과 모양은 캔버스가 이어서 정한다. 오류: 할당 실패
    // (표는 그대로다).
    Result<void> AddWire(const nodegraph::GraphEdge& edge) noexcept;
    // 선 count개를 담을 자리를 미리 잡는다. 오류: 할당 실패.
    Result<void> ReserveWires(usize count) noexcept;
    void RemoveWire(const nodegraph::GraphEdge& edge) noexcept;
    GraphWireEntry* FindWire(const nodegraph::GraphEdge& edge) noexcept;
    const GraphWireEntry* FindWire(const nodegraph::GraphEdge& edge) const noexcept;

    usize WireCount() const noexcept {
        return wires_.Size();
    }

    // 선의 강조 전 모양을 바꾼다.
    void SetLook(GraphWireEntry& wire, const GraphWireLook& look) noexcept;
    // 선의 끝점(그래프 좌표)과 휘는 방향을 정한다. 화면에는 다음 ShowWires부터 나온다.
    void PlaceWire(GraphWireEntry& wire, Vec2 start, Vec2 end,
                   nodegraph::PinDirection startDirection,
                   nodegraph::PinDirection endDirection) noexcept;
    // 끝점을 모르는 선으로 둔다(그리지 않는다).
    void UnplaceWire(GraphWireEntry& wire) noexcept;

    // 보기 view의 panelSize 패널에 걸친 선을 고르고 패널 끝점을 정한다. 자르기 표지는 지운다. 오류:
    // 할당 실패(보이는 선이 없는 채다).
    Result<void> ShowWires(const GraphViewTransform& view, Vec2 panelSize) noexcept;

    // 화면에 걸친 선의 수와 그 index번째다(그리는 순서).
    usize VisibleWireCount() const noexcept {
        return visible_.Size();
    }

    GraphWireEntry& VisibleWireAt(usize index) noexcept {
        return wires_.ElementAt(visible_[index]);
    }

    const GraphWireEntry& VisibleWireAt(usize index) const noexcept {
        return wires_.ElementAt(visible_[index]);
    }

    // hover 강조 대상과 약화 섞기 비율(도메인 HoverDeemphasisDarkFraction)을 바꾼다. 핀 목록을 담지
    // 못하면 Warning 로그와 함께 강조를 지운다.
    void SetEmphasis(const GraphWireEmphasis& emphasis, float darkFraction) noexcept;

    // 미리보기 선을 바꾼다(빈 목록이면 지운다). 오류: 할당 실패(앞 미리보기는 지운 채다).
    Result<void> SetPreviewWires(Span<const GraphPreviewWire> wires) noexcept;

    usize PreviewWireCount() const noexcept {
        return previews_.Size();
    }

    const GraphPreviewWire& PreviewWireAt(usize index) const noexcept {
        return previews_[index].wire;
    }

    // 연결선 모양과 확대 배율이다(캔버스가 배치에서 준다 — GD-V36). 바뀌면 다시 그린다(선분은
    // 그리기에서 모양을 비교해 다시 나눈다).
    void SetWireForm(const GraphWireForm& form) noexcept;

    const GraphWireForm& WireForm() const noexcept {
        return form_;
    }

    // 연결선의 세기를 주는 쪽이다(빈 처리기면 평소 모양).
    void SetActivitySource(GraphWireActivitySource&& source) noexcept;

    // 선분을 다시 나눈 횟수다(WirePainter::BuildCount).
    uint64 SegmentBuildCount() const noexcept {
        return painter_.BuildCount();
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 미리보기 선 하나와 선분 캐시다.
    struct PreviewEntry {
        explicit PreviewEntry(Allocator& allocator) noexcept : segments(allocator) {
        }

        GraphPreviewWire wire;
        GraphWireSegments segments;
    };

    GraphWireEmphasis Emphasis() const noexcept {
        return {emphasisPins_.View(), emphasisWire_, emphasisImmediate_};
    }

    // 격자의 상자를 선에 맞춘다. 오류: 할당 실패(격자는 옛 상자 그대로다).
    Result<void> UpdateBounds(uint32 key, GraphWireEntry& wire) noexcept;
    void DropBounds(GraphWireEntry& wire) noexcept;
    bool Emphasized(const GraphWireEntry& wire) const noexcept;
    Result<void> PaintSignal(ui::PaintList& list, GraphWireEntry& wire, Span<const float> history,
                             int32 layer) const noexcept;
    void StartFade() noexcept;
    void StepFade() noexcept;

    // 그리기가 모양·선분 캐시를 고친다(const OnPaint).
    mutable SlotArray<GraphWireEntry> wires_;
    // 양 끝 → wires_의 번호다.
    HashMap<nodegraph::GraphEdge, uint32, GraphEdgeEndsHash, GraphEdgeEndsEqual> lookup_;
    spatial::BoundsGrid2 grid_;
    // 화면에 걸친 선의 번호다(넣은 차례 순).
    Array<uint32> visible_;
    uint64 nextSequence_ = 0;
    // 선 두께의 상한이다(화면에 걸친 선을 찾을 때 더하는 여유 — 표를 비울 때까지 줄지 않는다).
    float maxThickness_ = 0.0f;
    // 격자에 넣지 못한 변경이 있다(다음 ShowWires가 모두 다시 넣는다).
    bool boundsStale_ = false;
    mutable Array<PreviewEntry> previews_;
    mutable WirePainter painter_;
    mutable GraphWireRibbon ribbon_;
    GraphWireActivitySource activity_;
    Allocator& allocator_;
    // 강조 대상이다(GraphWireEmphasis를 담아 둔 것).
    Array<GraphPinRef> emphasisPins_;
    Optional<nodegraph::GraphEdge> emphasisWire_;
    bool emphasisImmediate_ = false;
    GraphWireForm form_;
    float darkFraction_ = 0.0f;
    // 강조 대상이 바뀐 프레임 시각(초)이다.
    double hoverStart_ = 0.0;
    SharedPtr<ui::UiTimer> fadeTimer_;
};

} // namespace rocks::editor
