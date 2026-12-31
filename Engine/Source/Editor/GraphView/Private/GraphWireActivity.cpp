#include <Core/Math/MathUtility.h>
#include <GraphView/GraphWireActivity.h>

namespace rocks::editor {

namespace {

// NaN과 범위 밖 값은 0에서 1로 자른다.
float ClampLevel(float level) noexcept {
    return level > 0.0f ? math::Min(level, 1.0f) : 0.0f;
}

float LevelAt(Span<const float> history, float fraction) noexcept {
    const float position = fraction * static_cast<float>(history.Size() - 1);
    const usize before = math::Min(static_cast<usize>(position), history.Size() - 1);
    const usize after = math::Min(before + 1, history.Size() - 1);
    const float from = ClampLevel(history[before]);
    return from + (ClampLevel(history[after]) - from) * (position - static_cast<float>(before));
}

} // namespace

GraphWireLook ApplyWireActivity(const GraphWireLook& look,
                                const GraphWireActivity& activity) noexcept {
    GraphWireLook out = look;
    const float level = ClampLevel(activity.level);
    const float shade = GraphDisabledWireColorScale + (1.0f - GraphDisabledWireColorScale) * level;
    switch (activity.kind) {
    case GraphWireActivityKind::Value:
        out.color = look.color * shade;
        break;
    case GraphWireActivityKind::Idle:
        out.color = look.color * GraphDisabledWireColorScale;
        out.thickness = GraphIdleWireThickness;
        break;
    case GraphWireActivityKind::Weight:
        out.color = look.color * shade;
        out.thickness = math::Lerp(GraphWeightWireMinThickness, GraphWeightWireMaxThickness, level);
        break;
    case GraphWireActivityKind::None:
    case GraphWireActivityKind::Signal:
        break;
    }

    return out;
}

Result<void> BuildWireRibbon(Span<const Vec2> points, Vec2 origin, Span<const float> history,
                             float thickness, float range, GraphWireRibbon& ribbon) noexcept {
    ribbon.peak = 0.0f;
    ribbon.upper.Clear();
    ribbon.lower.Clear();
    ribbon.triangles.Clear();
    float peak = 0.0f;
    for (const float level : history) {
        peak = math::Max(peak, ClampLevel(level));
    }

    float length = 0.0f;
    for (usize at = 1; at < points.Size(); ++at) {
        length += (points[at] - points[at - 1]).Length();
    }

    if (peak <= 0.0f || !(length > 0.0f) || !math::IsFinite(length)) {
        return Result<void>::Success();
    }

    const usize steps =
        math::Clamp(static_cast<usize>(math::Min(length / GraphWireRibbonStep,
                                                 static_cast<float>(MaxGraphWireRibbonSteps))),
                    usize{1}, MaxGraphWireRibbonSteps);
    if (auto sized = ribbon.upper.TryResize(steps + 1); !sized) {
        return sized;
    }

    if (auto sized = ribbon.lower.TryResize(steps + 1); !sized) {
        return sized;
    }

    if (auto reserved = ribbon.triangles.TryReserve(steps * 6); !reserved) {
        return reserved;
    }

    // 길이가 0인 선분은 방향이 없어 건너뛴다. length가 0보다 크므로 하나는 있다.
    const auto nextSegment = [&](usize from) noexcept {
        while (from < points.Size() && !((points[from] - points[from - 1]).Length() > 0.0f)) {
            ++from;
        }

        return from;
    };
    usize segment = nextSegment(1);
    float passed = 0.0f;
    float current = (points[segment] - points[segment - 1]).Length();
    for (usize step = 0; step <= steps; ++step) {
        const float fraction = static_cast<float>(step) / static_cast<float>(steps);
        const float distance = length * fraction;
        while (passed + current < distance) {
            const usize next = nextSegment(segment + 1);
            if (next == points.Size()) {
                // 반올림으로 끝을 조금 넘었다. 마지막 선분의 끝을 쓴다.
                break;
            }

            passed += current;
            segment = next;
            current = (points[segment] - points[segment - 1]).Length();
        }

        const Vec2 direction = (points[segment] - points[segment - 1]) / current;
        const Vec2 normal{-direction.y, direction.x};
        const Vec2 center = origin + points[segment - 1] +
                            direction * math::Clamp(distance - passed, 0.0f, current);
        const float width = thickness + range * LevelAt(history, fraction);
        const float edge = math::Max((width - GraphWireRibbonEdgeThickness) * 0.5f, 0.0f);
        ribbon.upper[step] = center - normal * edge;
        ribbon.lower[step] = center + normal * edge;
    }

    for (usize step = 0; step < steps; ++step) {
        const Vec2 quad[] = {ribbon.upper[step], ribbon.upper[step + 1], ribbon.lower[step + 1],
                             ribbon.upper[step], ribbon.lower[step + 1], ribbon.lower[step]};
        if (auto added = ribbon.triangles.TryAppend(Span<const Vec2>(quad)); !added) {
            return added;
        }
    }

    ribbon.peak = peak;
    return Result<void>::Success();
}

} // namespace rocks::editor
