#include <GraphView/GraphGrid.h>

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// UE FancyMod: 음수 값은 한 주기를 더해 [0, size] 쪽으로 둔다(값이 주기의 음의 배수면 size).
float GridMod(float value, float size) noexcept {
    return (value >= 0.0f ? 0.0f : size) + math::Fmod(value, size);
}

bool Finite(float value) noexcept {
    return value == value && value - value == 0.0f;
}

// 한 축의 선을 낸다. offset은 첫 선 자리(0 이하), length는 패널 길이, zero는 그래프 원점의 패널
// 좌표다.
Result<void> AddAxis(float offset, float cell, float length, float zero, bool vertical,
                     Array<GraphGridLine>& out) noexcept {
    usize count = 0;
    for (int32 index = 0; offset < length; offset += cell, ++index) {
        if (offset < 0.0f) {
            continue;
        }

        if (++count > MaxGraphGridLinesPerAxis) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        GraphGridLine line;
        line.position = offset;
        line.vertical = vertical;
        line.kind =
            index % GraphGridRulePeriod == 0 ? GraphGridLineKind::Rule : GraphGridLineKind::Regular;
        if (math::Abs(zero - offset) <= GraphGridOriginTolerance) {
            line.kind = GraphGridLineKind::Origin;
        }

        if (auto pushed = out.TryPushBack(line); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ComputeGraphGridLines(const GraphViewTransform& view, Vec2 panelSize,
                                   Array<GraphGridLine>& out) noexcept {
    out.Clear();
    if (!Finite(panelSize.x) || !Finite(panelSize.y) || panelSize.x < 0.0f || panelSize.y < 0.0f ||
        !Finite(view.viewOffset.x) || !Finite(view.viewOffset.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 칸이 너무 작게 보이면 두 배로 키운다(0.5에서 이미 두 배 — 16 × 0.5 = 8).
    const float zoom = view.Zoom();
    float inflation = 1.0f;
    while (zoom * inflation * GraphGridSnapSize <= GraphGridSmallestCell) {
        inflation *= 2.0f;
    }

    const float cell = GraphGridSnapSize * zoom * inflation;
    const float period = inflation * GraphGridSnapSize * static_cast<float>(GraphGridRulePeriod);
    const float x0 = GridMod(view.viewOffset.x, period);
    const float y0 = GridMod(view.viewOffset.y, period);
    const Vec2 zero = view.GraphToPanel({0.0f, 0.0f});
    if (auto rows = AddAxis(-y0 * zoom, cell, panelSize.y, zero.y, false, out); !rows) {
        return rows;
    }

    return AddAxis(-x0 * zoom, cell, panelSize.x, zero.x, true, out);
}

} // namespace rocks::editor
