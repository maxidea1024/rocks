#include "RigPointCurve.h"

#include "RigElementAccess.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

Vec3d RigPointCurve::At(uint32 segment, double part, Vec3d& slope) const noexcept {
    if (type == RigSplineType::Hermite) {
        return OnHermite(segment, part, slope);
    }

    if (isClosed) {
        return OnClosedBSpline(segment, part, slope);
    }

    return OnOpenBSpline((segment + part) / SegmentCount(), slope);
}

Transform3d RigPointCurve::Blended(uint32 segment, double part) const noexcept {
    const Transform3d& start = points[segment];
    const Transform3d& end = points[(segment + 1) % points.Size()];
    if (part <= 0.0) {
        return start;
    }

    return part >= 1.0 ? end : BlendTransforms(start, end, part);
}

const Vec3d& RigPointCurve::Place(int64 index) const noexcept {
    const int64 count = static_cast<int64>(points.Size());
    return points[static_cast<usize>((index + count) % count)].translation;
}

Vec3d RigPointCurve::SlopeAt(int64 point) const noexcept {
    const int64 last = static_cast<int64>(points.Size()) - 1;
    if (isClosed || (point > 0 && point < last)) {
        return (Place(point + 1) - Place(point - 1)) * 0.5;
    }

    return point == 0 ? Place(1) - Place(0) : Place(last) - Place(last - 1);
}

Vec3d RigPointCurve::OnHermite(uint32 segment, double part, Vec3d& slope) const noexcept {
    const Vec3d& start = Place(segment);
    const Vec3d& end = Place(static_cast<int64>(segment) + 1);
    const Vec3d startSlope = SlopeAt(segment);
    const Vec3d endSlope = SlopeAt(static_cast<int64>(segment) + 1);
    const double square = part * part;
    const double cube = square * part;
    slope = (end - start) * (6.0 * part - 6.0 * square) +
            startSlope * (3.0 * square - 4.0 * part + 1.0) + endSlope * (3.0 * square - 2.0 * part);
    return start * (2.0 * cube - 3.0 * square + 1.0) + end * (3.0 * square - 2.0 * cube) +
           startSlope * (cube - 2.0 * square + part) + endSlope * (cube - square);
}

Vec3d RigPointCurve::OnClosedBSpline(uint32 segment, double part, Vec3d& slope) const noexcept {
    const double rest = 1.0 - part;
    const double square = part * part;
    const double cube = square * part;
    const Vec3d& first = Place(static_cast<int64>(segment) - 1);
    const Vec3d& second = Place(segment);
    const Vec3d& third = Place(static_cast<int64>(segment) + 1);
    const Vec3d& fourth = Place(static_cast<int64>(segment) + 2);
    slope = (second - first) * (rest * rest) +
            (third - second) * (1.0 + 2.0 * part - 2.0 * square) + (fourth - third) * square;
    return (first * (rest * rest * rest) + second * (3.0 * cube - 6.0 * square + 4.0) +
            third * (3.0 * (part + square - cube) + 1.0) + fourth * cube) /
           6.0;
}

// de Boor의 방법이다. 마디점은 0부터 1씩이고 양끝에서 degree번 겹친다.
Vec3d RigPointCurve::OnOpenBSpline(double ratio, Vec3d& slope) const noexcept {
    constexpr int32 MaxDegree = 3;
    const int32 count = static_cast<int32>(points.Size());
    const int32 degree = math::Min(MaxDegree, count - 1);
    const int32 spans = count - degree;
    const double place = ratio * spans;
    const int32 span = math::Min(static_cast<int32>(place), spans - 1);
    const auto knot = [degree, spans, span](int32 index) noexcept {
        return static_cast<double>(math::Clamp(index + span - degree, 0, spans));
    };

    Vec3d values[MaxDegree + 1];
    for (int32 index = 0; index <= degree; ++index) {
        values[index] = Place(span + index);
    }

    for (int32 level = 1; level <= degree; ++level) {
        if (level == degree) {
            slope = values[degree] - values[degree - 1];
        }

        for (int32 index = degree; index >= level; --index) {
            const double start = knot(index);
            const double end = knot(index + 1 + degree - level);
            const double part = (place - start) / (end - start);
            values[index] = values[index - 1] * (1.0 - part) + values[index] * part;
        }
    }

    return values[degree];
}

} // namespace rocks::rig_nodes
