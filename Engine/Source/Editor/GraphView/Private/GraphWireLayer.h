#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphPreviewWire.h>
#include <GraphView/GraphWireActivity.h>
#include <GraphView/GraphWireLook.h>
#include <GraphView/WirePainter.h>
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
    // 강조 전 모양이다(끝 노드를 다시 채우면 다시 정한다).
    GraphWireLook look;
    // 두 끝점(패널 좌표)이다. placed는 두 끝 핀을 모두 찾았는지, visible은 곡선 상자가 패널과
    // 겹치는지다.
    Vec2 start{};
    Vec2 end{};
    // 두 끝의 휘는 방향이다. 거꾸로 흐르는 재경유에 닿은 끝은 뒤집힌다(11.4.15절 GD-V123).
    nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output;
    nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input;
    bool placed = false;
    bool visible = false;
    // 끝점을 못 찾은 경고를 이미 남겼는지다(배치마다 되풀이하지 않는다).
    bool loggedMissing = false;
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
// 쥐고 화면 안 선만 WirePainter로 그린다(패널 좌표 — 확대 변환 없음, GD-V6). 적중은 캔버스가 한다
// (HitTestGraph — 이 층은 포인터를 받지 않는다). hover 강조 대상이 바뀌면 그 프레임 시각부터 fade를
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
    // 선 하나를 표 끝에 더한다(이미 있으면 그대로 — O(E) 찾기). 오류: 할당 실패.
    Result<void> AddWire(const nodegraph::GraphEdge& edge) noexcept;
    // 전체 재구성용이다. 중복을 찾지 않고 끝에 더한다 — 그래프 간선은 검증이 겹치지 않게 지킨다
    // (GI5). 오류: 할당 실패.
    Result<void> ReserveWires(usize count) noexcept;
    Result<void> AppendWire(const nodegraph::GraphEdge& edge) noexcept;
    void RemoveWire(const nodegraph::GraphEdge& edge) noexcept;
    GraphWireEntry* FindWire(const nodegraph::GraphEdge& edge) noexcept;
    const GraphWireEntry* FindWire(const nodegraph::GraphEdge& edge) const noexcept;

    usize WireCount() const noexcept {
        return wires_.Size();
    }

    GraphWireEntry& WireAt(usize index) noexcept {
        return wires_[index];
    }

    const GraphWireEntry& WireAt(usize index) const noexcept {
        return wires_[index];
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

    bool Emphasized(const GraphWireEntry& wire) const noexcept;
    Result<void> PaintSignal(ui::PaintList& list, GraphWireEntry& wire, Span<const float> history,
                             int32 layer) const noexcept;
    void StartFade() noexcept;
    void StepFade() noexcept;

    // 그리기가 모양·선분 캐시를 고친다(const OnPaint).
    mutable Array<GraphWireEntry> wires_;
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
