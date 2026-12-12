#include <Core/Math/MathUtility.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/WirePainter.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

bool FinitePoint(Vec2 point) noexcept {
    return math::IsFinite(point.x) && math::IsFinite(point.y);
}

// 캐시한 선분을 그대로 쓸 수 있는지다(차가 허용 오차 안이고 방향이 같다).
bool SegmentsMatch(const GraphWireSegments& segments, Vec2 delta,
                   nodegraph::PinDirection startDirection, nodegraph::PinDirection endDirection,
                   const GraphWireForm& form) noexcept {
    // 곡선 모양은 배율과 무관하다(차에 이미 들어 있다). 꺾은선은 꺾임 길이가 배율을 따른다.
    const bool sameForm = segments.form.shape == form.shape &&
                          (form.shape == GraphWireShape::Curve || segments.form.zoom == form.zoom);
    return segments.valid && sameForm && segments.startDirection == startDirection &&
           segments.endDirection == endDirection &&
           math::Abs(segments.delta.x - delta.x) <= GraphWireSegmentReuseTolerance &&
           math::Abs(segments.delta.y - delta.y) <= GraphWireSegmentReuseTolerance;
}

} // namespace

WirePainter::WirePainter(Allocator& allocator) noexcept : scratch_(allocator) {
}

Result<void> WirePainter::Paint(ui::PaintList& list, const ui::Geometry& geometry,
                                GraphWireSegments& segments, Vec2 start, Vec2 end,
                                nodegraph::PinDirection startDirection,
                                nodegraph::PinDirection endDirection, const GraphWireForm& form,
                                const GraphWireLook& look, int32 layer) noexcept {
    if (!FinitePoint(start) || !FinitePoint(end)) {
        segments.valid = false;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec2 delta = end - start;
    if (!SegmentsMatch(segments, delta, startDirection, endDirection, form)) {
        // 시작점을 원점으로 둔 선을 나눈다(모양은 차·방향·form에만 달려 있다).
        segments.valid = false;
        const GraphWireCurve curve =
            ComputeWirePath(Vec2{}, delta, form, startDirection, endDirection);
        if (auto flattened = FlattenWireCurve(curve, segments.points); !flattened) {
            return flattened;
        }

        segments.delta = delta;
        segments.startDirection = startDirection;
        segments.endDirection = endDirection;
        segments.form = form;
        segments.valid = true;
        ++buildCount_;
    }

    if (auto sized = scratch_.TryResize(segments.points.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < segments.points.Size(); ++index) {
        scratch_[index] = start + segments.points[index];
    }

    ui::LineStyle style;
    style.color = look.color;
    style.thickness = look.thickness;
    // 연결선은 늘 antialias 선이다(가장자리 필터 — 계단 없이 깔끔하게, UE Slate 연결선과 같다).
    style.antialias = true;
    return list.TryAddLines(geometry, scratch_.View(), style, layer);
}

} // namespace rocks::editor
