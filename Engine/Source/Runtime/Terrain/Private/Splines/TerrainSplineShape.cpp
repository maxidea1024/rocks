#include <Terrain/Splines/TerrainSplineShape.h>

#include <Core/Math/Rotator.h>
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

} // namespace

TerrainSplineShape::TerrainSplineShape() noexcept
    : points_(TerrainAllocator()), pointSides_(TerrainAllocator()),
      pointSideEnds_(TerrainAllocator()), segmentPoints_(TerrainAllocator()),
      segmentEnds_(TerrainAllocator()) {
}

void TerrainSplineShape::Clear() noexcept {
    points_.Clear();
    pointSides_.Clear();
    pointSideEnds_.Clear();
    segmentPoints_.Clear();
    segmentEnds_.Clear();
    bounds_ = Box<double>::Empty();
    skipped_ = 0;
}

Result<void> TerrainSplineShape::Build(const TerrainSplineNetwork& network) noexcept {
    Clear();
    for (uint32 index = 0; index < network.points.Size(); ++index) {
        const TerrainSplinePointValues& values = network.points[index];
        PointShape point;
        point.shape = TerrainSplinePointShape(values);
        point.isValid = values.IsUsable() && point.shape.HasFiniteEdges();
        if (point.isValid) {
            bounds_ = SplineShapeExpanded(bounds_, point.shape);
        } else {
            ++skipped_;
        }

        if (auto added = points_.TryPushBack(point); !added) {
            Clear();
            return added;
        }

        if (auto added = AddPointSides(network, index); !added) {
            Clear();
            return added;
        }

        bounds_ = point.isValid ? bounds_.Union(PointBounds(index)) : bounds_;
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

Result<void> TerrainSplineShape::AddPointSides(const TerrainSplineNetwork& network,
                                               uint32 point) noexcept {
    const usize begin = pointSides_.Size();
    const TerrainSplinePointValues& values = network.points[point];
    const PointShape& own = points_[point];
    const auto yawOf = [&values](const TerrainSplineCurvePoint& side) noexcept {
        return Rotator<double>::FromDirection(side.center - values.location).yaw;
    };
    // yaw가 같으면 이어진 순서다.
    const auto insert = [&](const TerrainSplineSocket& socket) noexcept -> Result<void> {
        const TerrainSplineCurvePoint side =
            TerrainSplineConnectionShape(values, TerrainSplineConnectionPlace(values, socket));
        if (!side.HasFiniteEdges()) {
            return Result<void>::Success();
        }

        usize at = pointSides_.Size();
        while (at > begin && yawOf(side) < yawOf(pointSides_[at - 1])) {
            --at;
        }

        return pointSides_.TryInsert(side, at);
    };
    if (own.isValid && values.HasMesh()) {
        for (const TerrainSplineSegmentValues& segment : network.segments) {
            if (segment.startPoint == point) {
                if (auto added = insert(segment.startSocket); !added) {
                    return added;
                }
            }

            if (segment.endPoint == point) {
                if (auto added = insert(segment.endSocket); !added) {
                    return added;
                }
            }
        }
    }

    if (own.isValid && pointSides_.Size() == begin) {
        if (auto added = pointSides_.TryPushBack(own.shape); !added) {
            return added;
        }
    }

    return pointSideEnds_.TryPushBack(pointSides_.Size());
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

Span<const TerrainSplineCurvePoint> TerrainSplineShape::PointSides(usize point) const noexcept {
    const usize end = pointSideEnds_[point];
    const usize begin = point == 0 ? 0 : pointSideEnds_[point - 1];
    return Span<const TerrainSplineCurvePoint>(pointSides_.Data() + begin, end - begin);
}

Box<double> TerrainSplineShape::PointBounds(usize point) const noexcept {
    Box<double> box = Box<double>::Empty();
    for (const TerrainSplineCurvePoint& side : PointSides(point)) {
        box = SplineShapeExpanded(box, side);
    }

    return box;
}

Box<double> TerrainSplineShape::SegmentBounds(usize segment) const noexcept {
    Box<double> box = Box<double>::Empty();
    for (const TerrainSplineCurvePoint& point : SegmentPoints(segment)) {
        box = SplineShapeExpanded(box, point);
    }

    return box;
}

} // namespace rocks
