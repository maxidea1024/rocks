#include <Terrain/Splines/TerrainSplineShape.h>

#include <Platform/Fatal.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/TerrainAllocator.h>

// 계산한 spline 모양이다(Docs/Design/Terrain 8.12.2절).
namespace rocks {

namespace {

// 가운데와 감쇠가 끝나는 네 자리를 담는다. 안쪽 자리는 그 사이에 있다.
Box<double> SplineShapeExpanded(const Box<double>& box,
                                const TerrainSplineCurvePoint& point) noexcept {
    return box.ExpandedToInclude(point.center)
        .ExpandedToInclude(point.falloffLeft)
        .ExpandedToInclude(point.falloffRight)
        .ExpandedToInclude(point.layerFalloffLeft)
        .ExpandedToInclude(point.layerFalloffRight);
}

bool IsFiniteSplineShape(const TerrainSplineCurvePoint& point) noexcept {
    return point.center.IsFinite() && point.falloffLeft.IsFinite() &&
           point.falloffRight.IsFinite() && point.layerFalloffLeft.IsFinite() &&
           point.layerFalloffRight.IsFinite();
}

} // namespace

TerrainSplineShape::TerrainSplineShape() noexcept
    : points_(TerrainAllocator()), segmentPoints_(TerrainAllocator()),
      segmentEnds_(TerrainAllocator()) {
}

void TerrainSplineShape::Clear() noexcept {
    points_.Clear();
    segmentPoints_.Clear();
    segmentEnds_.Clear();
    bounds_ = Box<double>::Empty();
    skipped_ = 0;
}

Result<void> TerrainSplineShape::Build(const TerrainSplineNetwork& network) noexcept {
    Clear();
    for (const TerrainSplinePointValues& values : network.points) {
        PointShape point;
        point.shape = TerrainSplinePointShape(values);
        point.isValid = values.IsFinite() && IsFiniteSplineShape(point.shape);
        if (point.isValid) {
            bounds_ = SplineShapeExpanded(bounds_, point.shape);
        } else {
            ++skipped_;
        }

        if (auto added = points_.TryPushBack(point); !added) {
            Clear();
            return added;
        }
    }

    Array<TerrainSplineCurvePoint> points(TerrainAllocator());
    for (usize segment = 0; segment < network.segments.Size(); ++segment) {
        auto built = BuildTerrainSplineSegmentPoints(network, segment, points);
        if (!built && built.Error() != ErrorCode::InvalidArgument) {
            Clear();
            return built;
        }

        skipped_ += built ? 0 : 1;
        if (auto added = segmentPoints_.TryAppend(points.View()); !added) {
            Clear();
            return added;
        }

        if (auto added = segmentEnds_.TryPushBack(segmentPoints_.Size()); !added) {
            Clear();
            return added;
        }

        bounds_ = points.IsEmpty() ? bounds_ : bounds_.Union(SegmentBounds(segment));
    }

    return Result<void>::Success();
}

const TerrainSplineCurvePoint* TerrainSplineShape::Point(usize point) const noexcept {
    const PointShape& entry = points_[point];
    return entry.isValid ? &entry.shape : nullptr;
}

Span<const TerrainSplineCurvePoint>
TerrainSplineShape::SegmentPoints(usize segment) const noexcept {
    const usize end = segmentEnds_[segment];
    const usize begin = segment == 0 ? 0 : segmentEnds_[segment - 1];
    return Span<const TerrainSplineCurvePoint>(segmentPoints_.Data() + begin, end - begin);
}

Box<double> TerrainSplineShape::SegmentBounds(usize segment) const noexcept {
    Box<double> box = Box<double>::Empty();
    for (const TerrainSplineCurvePoint& point : SegmentPoints(segment)) {
        box = SplineShapeExpanded(box, point);
    }

    return box;
}

} // namespace rocks
