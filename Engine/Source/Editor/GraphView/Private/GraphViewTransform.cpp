#include <GraphView/GraphFit.h>
#include <GraphView/GraphViewTransform.h>

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

const GraphZoomLevel& LevelAt(int32 level) noexcept {
    return GraphZoomLevels[math::Clamp(level, 0, GraphZoomLevelCount - 1)];
}

} // namespace

float GraphViewTransform::Zoom() const noexcept {
    return LevelAt(zoomLevel).amount;
}

GraphDetail GraphViewTransform::Detail() const noexcept {
    return LevelAt(zoomLevel).detail;
}

Vec2 GraphViewTransform::GraphToPanel(Vec2 graph) const noexcept {
    const float zoom = Zoom();
    return {(graph.x - viewOffset.x) * zoom, (graph.y - viewOffset.y) * zoom};
}

Vec2 GraphViewTransform::PanelToGraph(Vec2 panel) const noexcept {
    const float zoom = Zoom();
    return {panel.x / zoom + viewOffset.x, panel.y / zoom + viewOffset.y};
}

bool GraphViewTransform::ZoomAbout(Vec2 panelPoint, int32 delta, bool allowLimitBreak) noexcept {
    const Vec2 kept = PanelToGraph(panelPoint);
    const int32 old = math::Clamp(zoomLevel, 0, GraphZoomLevelCount - 1);
    // UE ChangeZoomLevel: 1:1 위로는 Ctrl로만 넘어가고, 이미 위면 자유롭다.
    const bool fullRange = (old == GraphDefaultZoomLevel && delta > 0 && allowLimitBreak) ||
                           old > GraphDefaultZoomLevel;
    const int32 upper = fullRange ? GraphZoomLevelCount - 1 : GraphDefaultZoomLevel;
    // 큰 delta의 덧셈 넘침을 피해 먼저 자른다(단계 수보다 큰 이동은 끝까지와 같다).
    const int32 step = math::Clamp(delta, -GraphZoomLevelCount, GraphZoomLevelCount);
    zoomLevel = math::Clamp(old + step, 0, upper);
    const float zoom = Zoom();
    viewOffset = {kept.x - panelPoint.x / zoom, kept.y - panelPoint.y / zoom};
    return zoomLevel != old;
}

void GraphViewTransform::SetZoomAmount(float amount) noexcept {
    for (int32 level = 0; level < GraphZoomLevelCount; ++level) {
        if (amount <= GraphZoomLevels[level].amount) {
            zoomLevel = level;
            return;
        }
    }

    zoomLevel = GraphDefaultZoomLevel;
}

Vec2 GraphViewTransform::Center(Vec2 panelSize) const noexcept {
    return PanelToGraph({panelSize.x * 0.5f, panelSize.y * 0.5f});
}

void GraphViewTransform::SetCenter(Vec2 graphPoint, Vec2 panelSize) noexcept {
    const float zoom = Zoom();
    viewOffset = {graphPoint.x - panelSize.x * 0.5f / zoom,
                  graphPoint.y - panelSize.y * 0.5f / zoom};
}

void GraphViewTransform::Pan(Vec2 panelDelta) noexcept {
    const float zoom = Zoom();
    viewOffset = {viewOffset.x - panelDelta.x / zoom, viewOffset.y - panelDelta.y / zoom};
}

int32 GraphWheelSteps(float wheel) noexcept {
    if (!(wheel == wheel) || wheel == 0.0f) {
        return 0;
    }

    // 0에서 먼 쪽 올림(UE FMath::RoundFromZero) — 단계 수보다 큰 값은 끝까지와 같아 자른다.
    const float limit = static_cast<float>(GraphZoomLevelCount);
    const float rounded = wheel > 0.0f ? math::Ceil(wheel) : math::Floor(wheel);
    return static_cast<int32>(math::Clamp(rounded, -limit, limit));
}

Optional<GraphViewTransform> FitGraphBox(Span<const Box2<float>> boxes, Vec2 panelSize) noexcept {
    if (boxes.Size() == 0 || !(panelSize.x > 0.0f) || !(panelSize.y > 0.0f)) {
        return {};
    }

    Vec2 lower = boxes[0].min;
    Vec2 upper = boxes[0].max;
    for (const Box2<float>& box : boxes) {
        lower = {math::Min(lower.x, box.min.x), math::Min(lower.y, box.min.y)};
        upper = {math::Max(upper.x, box.max.x), math::Max(upper.y, box.max.y)};
    }

    lower = {lower.x - GraphFitPadding, lower.y - GraphFitPadding};
    upper = {upper.x + GraphFitPadding, upper.y + GraphFitPadding};
    const Vec2 desired{upper.x - lower.x, upper.y - lower.y};

    // UE ZoomToLocation: 처음 들어가지 않는 단계의 앞 단계, 모두 들어가면 1:1. UE는 1:1 앞
    // 단계까지만 검사해 0.875에서 들어가면 1:1이 넘쳐도 1:1을 고른다 — Rocks는 1:1도 검사해 잘리지
    // 않는다.
    GraphViewTransform view;
    view.zoomLevel = GraphDefaultZoomLevel;
    for (int32 level = 0; level <= GraphDefaultZoomLevel; ++level) {
        const float zoom = GraphZoomLevels[level].amount;
        if (desired.x > panelSize.x / zoom || desired.y > panelSize.y / zoom) {
            view.zoomLevel = math::Max(0, level - 1);
            break;
        }
    }

    view.SetCenter({(lower.x + upper.x) * 0.5f, (lower.y + upper.y) * 0.5f}, panelSize);
    return view;
}

} // namespace rocks::editor
