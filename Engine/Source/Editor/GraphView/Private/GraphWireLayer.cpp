#include "GraphWireLayer.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

namespace {

bool SameEmphasis(const GraphWireEmphasis& left, const GraphWireEmphasis& right) noexcept {
    if (left.immediate != right.immediate || left.pins.Size() != right.pins.Size() ||
        static_cast<bool>(left.wire) != static_cast<bool>(right.wire)) {
        return false;
    }

    for (usize index = 0; index < left.pins.Size(); ++index) {
        if (!(left.pins[index] == right.pins[index])) {
            return false;
        }
    }

    return !left.wire || SameGraphEdgeEnds(*left.wire, *right.wire);
}

// 강조 fade가 끝나는 지난 시간(초)이다.
constexpr double WireFadeEndSeconds = GraphWireHoverFadeDelay + GraphWireHoverFadePeriod;

} // namespace

GraphWireLayer::GraphWireLayer(Allocator& allocator) noexcept
    : Element(allocator), wires_(allocator), previews_(allocator), painter_(allocator),
      ribbon_(allocator), allocator_(allocator), emphasisPins_(allocator) {
    // 연결선 적중은 캔버스가 한다(HitTestGraph).
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphWireLayer::~GraphWireLayer() noexcept = default;

void GraphWireLayer::ClearWires() noexcept {
    wires_.Clear();
    InvalidatePaint();
}

Result<void> GraphWireLayer::AddWire(const nodegraph::GraphEdge& edge) noexcept {
    if (FindWire(edge) != nullptr) {
        return Result<void>::Success();
    }

    return AppendWire(edge);
}

Result<void> GraphWireLayer::ReserveWires(usize count) noexcept {
    return wires_.TryReserve(count);
}

Result<void> GraphWireLayer::AppendWire(const nodegraph::GraphEdge& edge) noexcept {
    GraphWireEntry entry(allocator_);
    entry.edge = edge;
    if (auto pushed = wires_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    InvalidatePaint();
    return Result<void>::Success();
}

void GraphWireLayer::RemoveWire(const nodegraph::GraphEdge& edge) noexcept {
    for (usize index = 0; index < wires_.Size(); ++index) {
        if (SameGraphEdgeEnds(wires_[index].edge, edge)) {
            (void)wires_.TryRemoveAt(index);
            InvalidatePaint();
            return;
        }
    }
}

GraphWireEntry* GraphWireLayer::FindWire(const nodegraph::GraphEdge& edge) noexcept {
    for (GraphWireEntry& wire : wires_) {
        if (SameGraphEdgeEnds(wire.edge, edge)) {
            return &wire;
        }
    }

    return nullptr;
}

const GraphWireEntry* GraphWireLayer::FindWire(const nodegraph::GraphEdge& edge) const noexcept {
    for (const GraphWireEntry& wire : wires_) {
        if (SameGraphEdgeEnds(wire.edge, edge)) {
            return &wire;
        }
    }

    return nullptr;
}

Result<void> GraphWireLayer::SetPreviewWires(Span<const GraphPreviewWire> wires) noexcept {
    InvalidatePaint();
    // 수가 같으면 선분 캐시를 둔 채 끝점·모양만 바꾼다(끄는 동안 이동마다 불린다).
    if (wires.Size() != previews_.Size()) {
        previews_.Clear();
        if (auto reserved = previews_.TryReserve(wires.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < wires.Size(); ++index) {
            if (auto pushed = previews_.TryPushBack(PreviewEntry(allocator_)); !pushed) {
                previews_.Clear();
                return pushed;
            }
        }
    }

    for (usize index = 0; index < wires.Size(); ++index) {
        previews_[index].wire = wires[index];
    }

    return Result<void>::Success();
}

void GraphWireLayer::SetEmphasis(const GraphWireEmphasis& emphasis, float darkFraction) noexcept {
    const bool changed = !SameEmphasis(emphasis, Emphasis());
    if (!changed && darkFraction == darkFraction_) {
        return;
    }

    darkFraction_ = darkFraction;
    if (changed) {
        const bool running = emphasisImmediate_ && emphasis.immediate;
        emphasisPins_.Clear();
        emphasisWire_ = emphasis.wire;
        emphasisImmediate_ = emphasis.immediate;
        if (auto kept = emphasisPins_.TryAppend(emphasis.pins); !kept) {
            Log::Warning(LogGraphView, "A graph wire layer could not keep its emphasis ({Error})",
                         ErrorCodeName(kept.Error()));
            emphasisPins_.Clear();
        }

        // 대상이 바뀌면 그 프레임 시각부터 다시 잰다(UE도 hover가 바뀐 시각부터 지연을 센다).
        // 연결선 hover와 표시한 핀은 지연 없이 바로 fade를 시작한다(UE SGraphPanel::
        // OnSplineHoverStateChanged가 시작 시각을 지연만큼 당긴다).
        if (!running) {
            hoverStart_ = FindFrameTime().current;
            if (emphasisWire_ || emphasisImmediate_) {
                hoverStart_ -= GraphWireHoverFadeDelay;
            }

            fadeTimer_.Reset();
            if (!Emphasis().Empty()) {
                StartFade();
            }
        }
    }

    InvalidatePaint();
}

void GraphWireLayer::StartFade() noexcept {
    // 트리 밖(헤드리스)이면 타이머 주인이 될 수 없다 — 다음 그리기가 그 시각의 비율을 쓴다.
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>();
    if (app == nullptr || self.Get() == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double delta) noexcept {
            (void)delta;
            StepFade();
        }));
    if (!timer) {
        Log::Warning(LogGraphView,
                     "A graph wire layer could not start its hover fade timer ({Error}); the "
                     "emphasis updates on the next repaint",
                     ErrorCodeName(timer.Error()));
        return;
    }

    fadeTimer_ = timer.Value();
}

void GraphWireLayer::StepFade() noexcept {
    InvalidatePaint();
    if (FindFrameTime().current - hoverStart_ >= WireFadeEndSeconds) {
        // 콜백 안에서 자기 타이머를 놓는다 — Application은 약한 참조로 든다.
        fadeTimer_.Reset();
    }
}

bool GraphWireLayer::Emphasized(const GraphWireEntry& wire) const noexcept {
    if (emphasisWire_ && SameGraphEdgeEnds(*emphasisWire_, wire.edge)) {
        return true;
    }

    for (const GraphPinRef& pin : emphasisPins_) {
        const bool output = pin.direction == nodegraph::PinDirection::Output;
        if ((output ? wire.edge.fromNode : wire.edge.toNode) == pin.node &&
            (output ? wire.edge.fromPin : wire.edge.toPin) == pin.pin) {
            return true;
        }
    }

    return false;
}

Vec2 GraphWireLayer::ComputeDesiredSize(float) const noexcept {
    return {};
}

void GraphWireLayer::SetWireForm(const GraphWireForm& form) noexcept {
    if (form.shape == form_.shape && form.zoom == form_.zoom) {
        return;
    }

    form_ = form;
    InvalidatePaint();
}

void GraphWireLayer::SetActivitySource(GraphWireActivitySource&& source) noexcept {
    activity_ = Move(source);
    InvalidatePaint();
}

Result<void> GraphWireLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return Result<void>::Success();
}

Result<void> GraphWireLayer::PaintSignal(ui::PaintList& list, GraphWireEntry& wire,
                                         Span<const float> history, int32 layer) const noexcept {
    // hover 강조로 굵어진 선도 띠의 폭은 평소 두께에서 센다(UE — 재생 중에는 강조가 굵기를 바꾸지
    // 않는다).
    if (auto built =
            BuildWireRibbon(wire.segments.points.View(), wire.start, history, wire.look.thickness,
                            wire.look.thickness * (GraphWireSignalMaxScale - 1.0f), ribbon_);
        !built) {
        return built;
    }

    wire.paintedSignal = ribbon_.peak;
    if (ribbon_.peak <= 0.0f) {
        return Result<void>::Success();
    }

    const ui::Geometry& geometry = GetGeometry();
    if (auto filled =
            list.TryAddTriangles(geometry, ribbon_.triangles.View(), wire.painted.color, layer);
        !filled) {
        return filled;
    }

    // 삼각형 가장자리의 계단을 antialias 선으로 덮는다.
    ui::LineStyle edge;
    edge.color = wire.painted.color;
    edge.thickness = GraphWireRibbonEdgeThickness;
    edge.antialias = true;
    if (auto upper = list.TryAddLines(geometry, ribbon_.upper.View(), edge, layer); !upper) {
        return upper;
    }

    return list.TryAddLines(geometry, ribbon_.lower.View(), edge, layer);
}

Result<void> GraphWireLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    const bool emphasis = !Emphasis().Empty();
    const float fraction =
        emphasis ? ComputeWireHoverFraction(list.GetFrameTime().current - hoverStart_) : 0.0f;
    for (GraphWireEntry& wire : wires_) {
        if (!wire.placed || !wire.visible) {
            continue;
        }

        wire.paintedOnce = true;
        wire.painted = emphasis
                           ? ApplyWireEmphasis(wire.look, Emphasized(wire), darkFraction_, fraction)
                           : wire.look;
        if (wire.sliced) {
            wire.painted.color.a *= GraphSlicedWireAlpha;
        }

        const GraphWireActivity activity =
            activity_.IsBound() ? activity_.Execute(wire.edge) : GraphWireActivity{};
        wire.painted = ApplyWireActivity(wire.painted, activity);
        // 값을 보이는 동안 두께는 세기의 뜻이다. 강조는 색만 바꾼다(UE와 같다).
        if (activity.kind != GraphWireActivityKind::None) {
            wire.painted.thickness = wire.look.thickness;
        }

        wire.paintedSignal = 0.0f;
        if (auto painted =
                painter_.Paint(list, geometry, wire.segments, wire.start, wire.end,
                               wire.startDirection, wire.endDirection, form_, wire.painted, layer);
            !painted) {
            return painted;
        }

        if (activity.kind == GraphWireActivityKind::Signal) {
            if (auto signal = PaintSignal(list, wire, activity.history, layer); !signal) {
                return signal;
            }
        }
    }

    // 미리보기 선은 표의 선 위다(같은 층, 나중 — UE DrawPreviewConnector).
    for (PreviewEntry& preview : previews_) {
        if (auto painted =
                painter_.Paint(list, geometry, preview.segments, preview.wire.start,
                               preview.wire.end, nodegraph::PinDirection::Output,
                               nodegraph::PinDirection::Input, form_, preview.wire.look, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
