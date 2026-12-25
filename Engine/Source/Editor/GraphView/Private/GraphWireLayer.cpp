#include "GraphWireLayer.h"

#include "GraphItemGrid.h"
#include "GraphViewLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphWireCurve.h>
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
    : Element(allocator), wires_(allocator), lookup_(allocator),
      grid_(MakeGraphItemGrid(allocator)), visible_(allocator), previews_(allocator),
      painter_(allocator), ribbon_(allocator), allocator_(allocator), emphasisPins_(allocator) {
    // 연결선 적중은 캔버스가 한다(HitTestGraph).
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphWireLayer::~GraphWireLayer() noexcept = default;

void GraphWireLayer::ClearWires() noexcept {
    wires_.Clear();
    lookup_.Clear();
    grid_.Clear();
    visible_.Clear();
    maxThickness_ = 0.0f;
    boundsStale_ = false;
    InvalidatePaint();
}

Result<void> GraphWireLayer::AddWire(const nodegraph::GraphEdge& edge) noexcept {
    if (lookup_.Contains(edge)) {
        return Result<void>::Success();
    }

    GraphWireEntry entry(allocator_);
    entry.edge = edge;
    entry.sequence = nextSequence_;
    auto added = wires_.TryAdd(Move(entry));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto indexed = lookup_.Insert(nodegraph::GraphEdge(edge), uint32(added.Value().index));
        !indexed) {
        (void)wires_.TryRemove(added.Value());
        return Result<void>::Failure(indexed.Error());
    }

    ++nextSequence_;
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> GraphWireLayer::ReserveWires(usize count) noexcept {
    if (auto reserved = lookup_.Reserve(count); !reserved) {
        return reserved;
    }

    return wires_.TryReserve(count);
}

void GraphWireLayer::RemoveWire(const nodegraph::GraphEdge& edge) noexcept {
    const uint32* found = lookup_.Find(edge);
    if (found == nullptr) {
        return;
    }

    const uint32 key = *found;
    DropBounds(wires_.ElementAt(key));
    (void)lookup_.Erase(edge);
    (void)wires_.TryRemove(wires_.HandleAt(key));
    for (usize index = 0; index < visible_.Size(); ++index) {
        if (visible_[index] == key) {
            (void)visible_.TryRemoveAt(index);
            break;
        }
    }

    InvalidatePaint();
}

GraphWireEntry* GraphWireLayer::FindWire(const nodegraph::GraphEdge& edge) noexcept {
    const uint32* key = lookup_.Find(edge);
    return key != nullptr ? &wires_.ElementAt(*key) : nullptr;
}

const GraphWireEntry* GraphWireLayer::FindWire(const nodegraph::GraphEdge& edge) const noexcept {
    const uint32* key = lookup_.Find(edge);
    return key != nullptr ? &wires_.ElementAt(*key) : nullptr;
}

void GraphWireLayer::SetLook(GraphWireEntry& wire, const GraphWireLook& look) noexcept {
    wire.look = look;
    maxThickness_ = math::Max(maxThickness_, look.thickness);
    InvalidatePaint();
}

void GraphWireLayer::PlaceWire(GraphWireEntry& wire, Vec2 start, Vec2 end,
                               nodegraph::PinDirection startDirection,
                               nodegraph::PinDirection endDirection) noexcept {
    wire.graphStart = start;
    wire.graphEnd = end;
    wire.startDirection = startDirection;
    wire.endDirection = endDirection;
    wire.placed = true;
    wire.loggedMissing = false;
    if (boundsStale_) {
        return;
    }

    if (auto updated = UpdateBounds(*lookup_.Find(wire.edge), wire); !updated) {
        // 다음 ShowWires가 모두 다시 넣는다.
        boundsStale_ = true;
        Log::Warning(LogGraphView,
                     "A graph wire layer could not index a wire ({Error}); it indexes all wires "
                     "again on the next arrange",
                     ErrorCodeName(updated.Error()));
    }
}

void GraphWireLayer::UnplaceWire(GraphWireEntry& wire) noexcept {
    wire.placed = false;
    DropBounds(wire);
}

void GraphWireLayer::DropBounds(GraphWireEntry& wire) noexcept {
    if (!wire.bounds.IsNull()) {
        (void)grid_.TryRemove(wire.bounds);
        wire.bounds = {};
    }
}

Result<void> GraphWireLayer::UpdateBounds(uint32 key, GraphWireEntry& wire) noexcept {
    // 유한하지 않은 끝은 상자로 알 수 없다(최소·최대가 다른 끝의 값을 남긴다).
    const bool finite = wire.graphStart.IsFinite() && wire.graphEnd.IsFinite();
    const Box2<double> bounds =
        finite ? GraphItemBounds(ComputeWireGraphBounds(wire.graphStart, wire.graphEnd,
                                                        wire.startDirection, wire.endDirection))
               : Box2<double>();
    if (!finite || !bounds.IsValid()) {
        // 자리가 유한하지 않은 노드에 닿은 선이다. 노드 층이 노드마다 알린다.
        DropBounds(wire);
        return Result<void>::Success();
    }

    if (!wire.bounds.IsNull()) {
        return grid_.TryUpdateBounds(wire.bounds, bounds);
    }

    auto added = grid_.TryAdd(bounds, key);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    wire.bounds = added.Value();
    return Result<void>::Success();
}

Result<void> GraphWireLayer::ShowWires(const GraphViewTransform& view, Vec2 panelSize) noexcept {
    for (const uint32 key : visible_) {
        GraphWireEntry& wire = wires_.ElementAt(key);
        wire.visible = false;
        wire.sliced = false;
    }

    visible_.Clear();
    InvalidatePaint();
    if (boundsStale_) {
        for (usize key = 0; key < wires_.SlotCount(); ++key) {
            GraphWireEntry* wire = wires_.FindAt(key);
            if (wire == nullptr || !wire->placed) {
                continue;
            }

            if (auto updated = UpdateBounds(static_cast<uint32>(key), *wire); !updated) {
                return updated;
            }
        }

        boundsStale_ = false;
    }

    // 강조한 두께만큼 넓혀 후보를 찾고, 모양 상자(곡선은 접선 기여, 꺾은선은 네 점)로 정한다.
    const float reach = maxThickness_ * GraphWireEmphasisThinScale / view.Zoom();
    const Box2<float> panel(view.PanelToGraph({0.0f, 0.0f}), view.PanelToGraph(panelSize));
    Result<void> collected = Result<void>::Success();
    auto queried =
        grid_.Query(GraphItemBounds(panel.ExpandedBy({reach, reach})),
                    [&](const spatial::BoundsGridHit& hit) noexcept {
                        const uint32 key = static_cast<uint32>(hit.userValue);
                        GraphWireEntry& wire = wires_.ElementAt(key);
                        wire.start = view.GraphToPanel(wire.graphStart);
                        wire.end = view.GraphToPanel(wire.graphEnd);
                        const Box2<float> bounds = ComputeWireBounds(ComputeWirePath(
                            wire.start, wire.end, form_, wire.startDirection, wire.endDirection));
                        const float margin = wire.look.thickness * GraphWireEmphasisThinScale;
                        if (bounds.max.x + margin < 0.0f || bounds.min.x - margin > panelSize.x ||
                            bounds.max.y + margin < 0.0f || bounds.min.y - margin > panelSize.y) {
                            return spatial::QueryControl::Continue;
                        }

                        collected = visible_.TryPushBack(key);
                        if (!collected) {
                            return spatial::QueryControl::Stop;
                        }

                        wire.visible = true;
                        return spatial::QueryControl::Continue;
                    });
    if (queried && collected) {
        algo::Sort(visible_.View(), [this](uint32 left, uint32 right) noexcept {
            return wires_.ElementAt(left).sequence < wires_.ElementAt(right).sequence;
        });
        return Result<void>::Success();
    }

    for (const uint32 key : visible_) {
        wires_.ElementAt(key).visible = false;
    }

    visible_.Clear();
    return Result<void>::Failure(queried ? collected.Error() : queried.Error());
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
    for (const uint32 key : visible_) {
        GraphWireEntry& wire = wires_.ElementAt(key);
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
