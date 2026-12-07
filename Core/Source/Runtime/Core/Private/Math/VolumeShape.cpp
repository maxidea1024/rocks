#include <Core/Math/VolumeShape.h>

#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>

#include <Base/InitializerList.h>

// 영역 형상 거리다(Docs/Design/EngineRuntime 28.2절).
namespace rocks {

namespace {

Result<double> InvalidVolume() noexcept {
    return Result<double>::Failure(ErrorCode::InvalidArgument);
}

bool NonNegativeFinite(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0;
}

// 원점 중심 구(반지름 radius)에 local 선분 p + t·d(t ∈ [0, 1])가 밖에서 처음 닿는 t다. 닿지
// 않으면 거짓이다.
bool SphereEntry(const Vec3d& p, const Vec3d& d, double radius, double& time) noexcept {
    const double a = Dot(d, d);
    if (a <= 0.0) {
        return false;
    }

    const double b = 2.0 * Dot(p, d);
    const double c = Dot(p, p) - radius * radius;
    const double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0) {
        return false;
    }

    const double t = (-b - math::Sqrt(discriminant)) / (2.0 * a);
    if (t < 0.0 || t > 1.0) {
        return false;
    }

    time = t;
    return true;
}

// 원점 중심 상자(반 크기 half — 축 정렬)에 local 선분이 처음 닿는 t다(slab).
bool BoxEntry(const Vec3d& p, const Vec3d& d, const Vec3d& half, double& time) noexcept {
    double nearest = 0.0;
    double farthest = 1.0;
    const double origin[3] = {p.x, p.y, p.z};
    const double direction[3] = {d.x, d.y, d.z};
    const double extent[3] = {half.x, half.y, half.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (direction[axis] == 0.0) {
            if (math::Abs(origin[axis]) > extent[axis]) {
                return false;
            }

            continue;
        }

        double t1 = (-extent[axis] - origin[axis]) / direction[axis];
        double t2 = (extent[axis] - origin[axis]) / direction[axis];
        if (t1 > t2) {
            const double swap = t1;
            t1 = t2;
            t2 = swap;
        }

        nearest = t1 > nearest ? t1 : nearest;
        farthest = t2 < farthest ? t2 : farthest;
        if (nearest > farthest) {
            return false;
        }
    }

    time = nearest;
    return true;
}

// 원점 중심 +Z 축 캡슐(축 선분 반 길이 segmentHalf, 반지름 radius)에 local 선분이 처음 닿는 t다.
// 밖에서 들어가는 첫 자리는 원기둥 옆면(축 범위 안)이나 두 반구 중 가장 이른 것이다(끝 원판은 반구
// 안에 있어 먼저 반구에 닿는다).
bool CapsuleEntry(const Vec3d& p, const Vec3d& d, double segmentHalf, double radius,
                  double& time) noexcept {
    bool found = false;
    double best = 1.0;
    const double a = d.x * d.x + d.y * d.y;
    if (a > 0.0) {
        const double b = 2.0 * (p.x * d.x + p.y * d.y);
        const double c = p.x * p.x + p.y * p.y - radius * radius;
        const double discriminant = b * b - 4.0 * a * c;
        if (discriminant >= 0.0) {
            const double t = (-b - math::Sqrt(discriminant)) / (2.0 * a);
            const double z = p.z + t * d.z;
            if (t >= 0.0 && t <= 1.0 && math::Abs(z) <= segmentHalf) {
                found = true;
                best = t;
            }
        }
    }

    for (const double capZ : {segmentHalf, -segmentHalf}) {
        double t = 0.0;
        if (SphereEntry(p - Vec3d(0.0, 0.0, capZ), d, radius, t) && (!found || t < best)) {
            found = true;
            best = t;
        }
    }

    if (found) {
        time = best;
    }

    return found;
}

bool ValidVolumeShape(const VolumeShape& shape) noexcept {
    if (!shape.center.IsFinite() || !shape.rotation.IsNormalized(ShapeUnitTolerance<double>)) {
        return false;
    }

    switch (shape.kind) {
    case VolumeShapeKind::Box:
        return NonNegativeFinite(shape.boxHalfExtent.x) &&
               NonNegativeFinite(shape.boxHalfExtent.y) && NonNegativeFinite(shape.boxHalfExtent.z);
    case VolumeShapeKind::Sphere:
        return NonNegativeFinite(shape.radius);
    case VolumeShapeKind::Capsule:
        return NonNegativeFinite(shape.radius) && NonNegativeFinite(shape.halfHeight) &&
               shape.halfHeight >= shape.radius;
    }

    return false;
}

} // namespace

Result<VolumeShape> VolumeShape::TryBox(const Vec3d& center, const Quatd& rotation,
                                        const Vec3d& halfExtent) noexcept {
    auto unit = rotation.TryNormalize();
    if (!unit || !center.IsFinite() || !NonNegativeFinite(halfExtent.x) ||
        !NonNegativeFinite(halfExtent.y) || !NonNegativeFinite(halfExtent.z)) {
        return Result<VolumeShape>::Failure(ErrorCode::InvalidArgument);
    }

    VolumeShape shape;
    shape.kind = VolumeShapeKind::Box;
    shape.center = center;
    shape.rotation = unit.Value();
    shape.boxHalfExtent = halfExtent;
    return Result<VolumeShape>::Success(shape);
}

Result<VolumeShape> VolumeShape::TrySphere(const Vec3d& center, double radius) noexcept {
    if (!center.IsFinite() || !NonNegativeFinite(radius)) {
        return Result<VolumeShape>::Failure(ErrorCode::InvalidArgument);
    }

    VolumeShape shape;
    shape.kind = VolumeShapeKind::Sphere;
    shape.center = center;
    shape.radius = radius;
    return Result<VolumeShape>::Success(shape);
}

Result<VolumeShape> VolumeShape::TryCapsule(const Vec3d& center, const Quatd& rotation,
                                            double radius, double halfHeight) noexcept {
    auto unit = rotation.TryNormalize();
    if (!unit || !center.IsFinite() || !NonNegativeFinite(radius) ||
        !NonNegativeFinite(halfHeight)) {
        return Result<VolumeShape>::Failure(ErrorCode::InvalidArgument);
    }

    VolumeShape shape;
    shape.kind = VolumeShapeKind::Capsule;
    shape.center = center;
    shape.rotation = unit.Value();
    shape.radius = radius;
    shape.halfHeight = halfHeight < radius ? radius : halfHeight;
    return Result<VolumeShape>::Success(shape);
}

Result<double> TryDistanceToVolume(const VolumeShape& shape, const Vec3d& point) noexcept {
    if (!point.IsFinite() || !ValidVolumeShape(shape)) {
        return InvalidVolume();
    }

    switch (shape.kind) {
    case VolumeShapeKind::Box: {
        const OrientedBox<double> box(shape.center, shape.rotation, shape.boxHalfExtent);
        auto squared = TryDistanceSquared(box, point);
        if (!squared) {
            return Result<double>::Failure(squared.Error());
        }

        return Result<double>::Success(math::Sqrt(squared.Value()));
    }

    case VolumeShapeKind::Sphere: {
        const double outside = (point - shape.center).Length() - shape.radius;
        return Result<double>::Success(outside > 0.0 ? outside : 0.0);
    }

    case VolumeShapeKind::Capsule: {
        // 축 선분은 center ± 회전Z × (halfHeight − radius)다.
        const Vec3d axis =
            shape.rotation.RotateVector(Vec3d(0.0, 0.0, shape.halfHeight - shape.radius));
        const Segment<double> segment(shape.center - axis, shape.center + axis);
        auto squared = TryDistanceSquared(segment, point);
        if (!squared) {
            return Result<double>::Failure(squared.Error());
        }

        const double outside = math::Sqrt(squared.Value()) - shape.radius;
        return Result<double>::Success(outside > 0.0 ? outside : 0.0);
    }
    }

    return InvalidVolume();
}

Result<VolumeSegmentEntry> TrySegmentEntry(const VolumeShape& shape, const Vec3d& start,
                                           const Vec3d& end) noexcept {
    if (!end.IsFinite()) {
        return Result<VolumeSegmentEntry>::Failure(ErrorCode::InvalidArgument);
    }

    auto startDistance = TryDistanceToVolume(shape, start);
    if (!startDistance) {
        return Result<VolumeSegmentEntry>::Failure(startDistance.Error());
    }

    VolumeSegmentEntry entry;
    if (startDistance.Value() <= 0.0) {
        entry.hit = true;
        return Result<VolumeSegmentEntry>::Success(entry);
    }

    // 형상 local 공간(중심 원점, 회전을 푼 축)에서 푼다.
    const Quatd inverse = shape.rotation.Conjugate();
    const Vec3d p = inverse.RotateVector(start - shape.center);
    const Vec3d d = inverse.RotateVector(end - start);
    double time = 0.0;
    switch (shape.kind) {
    case VolumeShapeKind::Box:
        entry.hit = BoxEntry(p, d, shape.boxHalfExtent, time);
        break;
    case VolumeShapeKind::Sphere:
        entry.hit = SphereEntry(p, d, shape.radius, time);
        break;
    case VolumeShapeKind::Capsule:
        entry.hit = CapsuleEntry(p, d, shape.halfHeight - shape.radius, shape.radius, time);
        break;
    }

    entry.time = entry.hit ? time : 0.0;
    return Result<VolumeSegmentEntry>::Success(entry);
}

} // namespace rocks
