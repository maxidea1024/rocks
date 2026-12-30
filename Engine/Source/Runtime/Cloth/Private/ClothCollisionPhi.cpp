#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

#include "ClothSolverInternal.h"

// 충돌 형상의 저장 정밀도와 거리 식이다(Docs/Design/ClothSimulation 11.4.2–11.4.3절 — Chaos
// TSphere·FCapsule·FTaperedCapsule·TAABB PhiWithNormal).
namespace rocks::cloth_solver {

namespace {

// Chaos float·double SafeNormalize 문턱(1e-4f)과 UE GetSafeNormal·Normalize·SMALL_NUMBER 문턱이다.
constexpr float ClothPhiSafeNormalizeEpsilonFloat = 1.0e-4f;
constexpr double ClothPhiSafeNormalizeEpsilonDouble = static_cast<double>(1.0e-4f);
constexpr double ClothPhiSmallNumberDouble = static_cast<double>(1.0e-8f);
constexpr float ClothPhiSmallNumberFloat = 1.0e-8f;
// UE TAABB::PhiWithNormal의 모서리 부호 갈래 문턱(UE_KINDA_SMALL_NUMBER — double 비교)이다.
constexpr double ClothPhiBoxCornerThreshold = static_cast<double>(1.0e-4f);
// Chaos FindClosestPointOnTriangle의 무게중심 여유(double(1e-4f))와 선분 퇴화 문턱(double
// 1e-4)이다.
constexpr double ClothPhiTriangleEpsilon = static_cast<double>(1.0e-4f);
constexpr double ClothPhiSegmentDegenerate = 1.0e-4;

Vec3 ClothPhiNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec3d ClothPhiWiden(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

// Chaos double SafeNormalize다: s < (double)1e-4f면 (1, 0, 0)·0, 아니면 성분 / √s와 √s다.
double ClothPhiSafeNormalize(Vec3d& value) noexcept {
    const double squared = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squared < ClothPhiSafeNormalizeEpsilonDouble) {
        value = Vec3d(1.0, 0.0, 0.0);
        return 0.0;
    }

    const double size = math::Sqrt(squared);
    value = Vec3d(value.x / size, value.y / size, value.z / size);
    return size;
}

// Chaos float SafeNormalize다(1e-4f).
float ClothPhiSafeNormalizeFloat(Vec3& value) noexcept {
    const float squared = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squared < ClothPhiSafeNormalizeEpsilonFloat) {
        value = Vec3(1.0f, 0.0f, 0.0f);
        return 0.0f;
    }

    const float size = math::Sqrt(squared);
    value = Vec3(value.x / size, value.y / size, value.z / size);
    return size;
}

// UE float 내적(x·x' + y·y' + z·z')이다.
float ClothPhiDot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// UE FMath::Clamp(v, low, high)다.
float ClothPhiClamp(float value, float low, float high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

double ClothPhiSphere(const ClothCollisionShape& shape, const Vec3d& point,
                      Vec3d& normal) noexcept {
    normal = point - shape.point0;
    return ClothPhiSafeNormalize(normal) - static_cast<double>(shape.radiusf0);
}

double ClothPhiCapsule(const ClothCollisionShape& shape, const Vec3d& point,
                       Vec3d& normal) noexcept {
    const Vec3 offset = ClothPhiNarrow(point - ClothPhiWiden(shape.segmentOrigin));
    const float along =
        ClothPhiClamp(ClothPhiDot(offset, shape.segmentAxis), 0.0f, shape.segmentLength);
    const Vec3 projected = shape.segmentAxis * along + shape.segmentOrigin;
    normal = point - ClothPhiWiden(projected);
    return ClothPhiSafeNormalize(normal) - static_cast<double>(shape.radiusf0);
}

double ClothPhiTaperedCapsule(const ClothCollisionShape& shape, const Vec3d& point,
                              Vec3d& normal) noexcept {
    const Vec3 offset = ClothPhiNarrow(point - ClothPhiWiden(shape.segmentOrigin));
    const float along =
        ClothPhiClamp(ClothPhiDot(offset, shape.segmentAxis), 0.0f, shape.segmentLength);
    const Vec3 closest = shape.segmentOrigin + shape.segmentAxis * along;
    float radius = shape.radiusf0 < shape.radiusf1 ? shape.radiusf1 : shape.radiusf0;
    if (shape.segmentLength > ClothPhiSmallNumberFloat) {
        const float alpha = along / shape.segmentLength;
        radius = shape.radiusf0 + alpha * (shape.radiusf1 - shape.radiusf0);
    }

    normal = point - ClothPhiWiden(closest);
    return ClothPhiSafeNormalize(normal) - static_cast<double>(radius);
}

double ClothPhiAxis(const Vec3d& value, int32 axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

Vec3d ClothPhiUnit(int32 axis) noexcept {
    return Vec3d(axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0);
}

double ClothPhiBoxComponent(double above, double below) noexcept {
    if (above > 0.0) {
        return above;
    }

    if (below > 0.0) {
        return -below;
    }

    return 0.0;
}

double ClothPhiSign(double value) noexcept {
    if (value > 0.0) {
        return 1.0;
    }

    if (value < 0.0) {
        return -1.0;
    }

    return value;
}

double ClothPhiBox(const ClothCollisionShape& shape, const Vec3d& point, Vec3d& normal) noexcept {
    const Vec3d& minimum = shape.point0;
    const Vec3d& maximum = shape.point1;
    const Vec3d above = point - maximum;
    const Vec3d below = minimum - point;
    const bool inside = point.x <= maximum.x && point.y <= maximum.y && point.z <= maximum.z &&
                        point.x >= minimum.x && point.y >= minimum.y && point.z >= minimum.z;
    if (inside) {
        // UE MaxAndAxis(MinDists, MaxDists)다: 성분마다 V1 > V2 ? V1 : V2, 축은 x > y 비교부터.
        const Vec3d largest(below.x > above.x ? below.x : above.x,
                            below.y > above.y ? below.y : above.y,
                            below.z > above.z ? below.z : above.z);
        int32 axis = 2;
        if (largest.x > largest.y) {
            axis = largest.x > largest.z ? 0 : 2;
        } else {
            axis = largest.y > largest.z ? 1 : 2;
        }

        // UE -AxisVector(k)는 성분 셋을 모두 부호 반전한다(다른 두 성분은 −0).
        const Vec3d unit = ClothPhiUnit(axis);
        normal = ClothPhiAxis(above, axis) > ClothPhiAxis(below, axis)
                     ? unit
                     : Vec3d(-unit.x, -unit.y, -unit.z);
        return ClothPhiAxis(largest, axis);
    }

    normal = Vec3d(ClothPhiBoxComponent(above.x, below.x), ClothPhiBoxComponent(above.y, below.y),
                   ClothPhiBoxComponent(above.z, below.z));
    const double phi = ClothPhiSafeNormalize(normal);
    if (phi < ClothPhiBoxCornerThreshold) {
        // UE Normalize다: 제곱합 > SMALL_NUMBER면 1/√ 곱, 아니면 그대로다.
        normal = Vec3d(ClothPhiSign(normal.x), ClothPhiSign(normal.y), ClothPhiSign(normal.z));
        const double squared = normal.x * normal.x + normal.y * normal.y + normal.z * normal.z;
        if (squared > ClothPhiSmallNumberDouble) {
            const double scale = 1.0 / math::Sqrt(squared);
            normal = Vec3d(normal.x * scale, normal.y * scale, normal.z * scale);
        }
    }

    return phi;
}

// 11.5.10절: Chaos ComputeBarycentricInPlane(double)이다.
void ClothPhiBarycentric(const Vec3d& p0, const Vec3d& p1, const Vec3d& p2, const Vec3d& point,
                         double& b0, double& b1) noexcept {
    const Vec3d p10 = p1 - p0;
    const Vec3d p20 = p2 - p0;
    const Vec3d pp0 = point - p0;
    const double size10 = p10.x * p10.x + p10.y * p10.y + p10.z * p10.z;
    const double size20 = p20.x * p20.x + p20.y * p20.y + p20.z * p20.z;
    const double projSides = Dot(p10, p20);
    const double projP1 = Dot(pp0, p10);
    const double projP2 = Dot(pp0, p20);
    const double denominator = size10 * size20 - projSides * projSides;
    b0 = (size20 * projP1 - projSides * projP2) / denominator;
    b1 = (size10 * projP2 - projSides * projP1) / denominator;
}

// Chaos FindClosestPointOnLineSegment(double — 길이² < 1e-4면 P0)다.
Vec3d ClothPhiSegmentPoint(const Vec3d& p0, const Vec3d& p1, const Vec3d& point) noexcept {
    const Vec3d p10 = p1 - p0;
    const Vec3d pp0 = point - p0;
    const double projection = Dot(p10, pp0);
    if (projection < 0.0) {
        return p0;
    }

    const double denominator = p10.x * p10.x + p10.y * p10.y + p10.z * p10.z;
    if (denominator < ClothPhiSegmentDegenerate) {
        return p0;
    }

    const double normalized = projection / denominator;
    if (normalized > 1.0) {
        return p1;
    }

    return Vec3d(p0.x + normalized * p10.x, p0.y + normalized * p10.y, p0.z + normalized * p10.z);
}

double ClothPhiDistanceSquared(const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d difference = a - b;
    return difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
}

// Chaos FindClosestPointOnTriangle(평면 위 점, P0, P1, P2, 원래 점)이다.
Vec3d ClothPhiTrianglePoint(const Vec3d& onPlane, const Vec3d& p0, const Vec3d& p1, const Vec3d& p2,
                            const Vec3d& point) noexcept {
    double b0 = 0.0;
    double b1 = 0.0;
    ClothPhiBarycentric(p0, p1, p2, onPlane, b0, b1);
    if (b0 >= -ClothPhiTriangleEpsilon && b0 <= 1.0 + ClothPhiTriangleEpsilon &&
        b1 >= -ClothPhiTriangleEpsilon && b1 <= 1.0 + ClothPhiTriangleEpsilon &&
        (b0 + b1) <= (1.0 + ClothPhiTriangleEpsilon)) {
        return onPlane;
    }

    const Vec3d closest10 = ClothPhiSegmentPoint(p0, p1, point);
    const Vec3d closest20 = ClothPhiSegmentPoint(p0, p2, point);
    const Vec3d closest21 = ClothPhiSegmentPoint(p1, p2, point);
    const double distance10 = ClothPhiDistanceSquared(point, closest10);
    const double distance20 = ClothPhiDistanceSquared(point, closest20);
    const double distance21 = ClothPhiDistanceSquared(point, closest21);
    if (distance10 < distance20) {
        return distance10 < distance21 ? closest10 : closest21;
    }

    return distance20 < distance21 ? closest20 : closest21;
}

// 11.5.10절: UE FConvex::PhiWithNormalInternal(double)이다.
double ClothPhiConvex(const cloth_convex::ClothConvexFaces& convex, const Vec3d& point,
                      Vec3d& normal) noexcept {
    const usize planeCount = convex.planes.Size();
    if (planeCount == 0) {
        return static_cast<double>(NumericLimits<float>::Max());
    }

    double maxPhi = NumericLimits<double>::Lowest();
    usize maxPlane = 0;
    for (usize index = 0; index < planeCount; ++index) {
        const cloth_convex::ClothConvexPlane& plane = convex.planes[index];
        const double phi = Dot(point - ClothPhiWiden(plane.point), ClothPhiWiden(plane.normal));
        if (phi > maxPhi) {
            maxPhi = phi;
            maxPlane = index;
        }
    }

    double phi = maxPhi;
    normal = ClothPhiWiden(convex.planes[maxPlane].normal);
    if (phi <= 0.0) {
        return phi;
    }

    // 밖이면 그 면의 부채꼴 삼각형에서 가장 가까운 점을 찾는다.
    const Array<int32>& face = convex.faces[maxPlane];
    const Vec3d onPlane(point.x - phi * normal.x, point.y - phi * normal.y,
                        point.z - phi * normal.z);
    ROCKS_ASSERT(face.Size() >= 3);
    double closestDistance = NumericLimits<double>::Max();
    Vec3d closest(0.0, 0.0, 0.0);
    const Vec3d a = ClothPhiWiden(convex.vertices[static_cast<usize>(face[0])]);
    for (usize index = 0; index + 2 < face.Size(); ++index) {
        const Vec3d b = ClothPhiWiden(convex.vertices[static_cast<usize>(face[index + 1])]);
        const Vec3d c = ClothPhiWiden(convex.vertices[static_cast<usize>(face[index + 2])]);
        const Vec3d candidate = ClothPhiTrianglePoint(onPlane, a, b, c, point);
        if (onPlane == point) {
            return phi;
        }

        const double distance = math::Sqrt(ClothPhiDistanceSquared(candidate, onPlane));
        if (distance < closestDistance) {
            closestDistance = distance;
            closest = candidate;
        }
    }

    const Vec3d difference = point - closest;
    phi = math::Sqrt(difference.x * difference.x + difference.y * difference.y +
                     difference.z * difference.z);
    if (phi > ClothPhiSmallNumberDouble) {
        normal = Vec3d(difference.x / phi, difference.y / phi, difference.z / phi);
    }

    return phi;
}

} // namespace

void StoreClothCollisionShape(ClothCollisionShape& shape) noexcept {
    switch (shape.kind) {
    case ClothCollisionShapeKind::Sphere:
        shape.radiusf0 = static_cast<float>(shape.radius0);
        break;
    case ClothCollisionShapeKind::Capsule: {
        // UE TSegment<float>(x1, x2): 축 = float(x2) − float(x1), 길이 = float SafeNormalize다.
        shape.segmentOrigin = ClothPhiNarrow(shape.point0);
        Vec3 axis = ClothPhiNarrow(shape.point1) - shape.segmentOrigin;
        shape.segmentLength = ClothPhiSafeNormalizeFloat(axis);
        shape.segmentAxis = axis;
        shape.radiusf0 = static_cast<float>(shape.radius0);
        break;
    }
    case ClothCollisionShapeKind::TaperedCapsule: {
        // UE FTaperedCapsule: 축 = float(GetSafeNormal(X2 − X1)), 높이 = float(‖X2 − X1‖)다.
        shape.segmentOrigin = ClothPhiNarrow(shape.point0);
        const Vec3d difference = shape.point1 - shape.point0;
        const double squared =
            difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
        Vec3d axis = difference;
        if (squared == 1.0) {
            axis = difference;
        } else if (squared < ClothPhiSmallNumberDouble) {
            axis = Vec3d(0.0, 0.0, 0.0);
        } else {
            const double scale = 1.0 / math::Sqrt(squared);
            axis = Vec3d(difference.x * scale, difference.y * scale, difference.z * scale);
        }

        shape.segmentAxis = ClothPhiNarrow(axis);
        shape.segmentLength = static_cast<float>(math::Sqrt(squared));
        shape.radiusf0 = static_cast<float>(shape.radius0);
        shape.radiusf1 = static_cast<float>(shape.radius1);
        break;
    }
    case ClothCollisionShapeKind::Box:
    case ClothCollisionShapeKind::Convex:
        break;
    }
}

double ClothCollisionPhi(const ClothCollisionShape& shape, const Vec3d& point, Vec3d& normal,
                         const cloth_convex::ClothConvexFaces* convex) noexcept {
    switch (shape.kind) {
    case ClothCollisionShapeKind::Sphere:
        return ClothPhiSphere(shape, point, normal);
    case ClothCollisionShapeKind::Capsule:
        return ClothPhiCapsule(shape, point, normal);
    case ClothCollisionShapeKind::TaperedCapsule:
        return ClothPhiTaperedCapsule(shape, point, normal);
    case ClothCollisionShapeKind::Box:
        return ClothPhiBox(shape, point, normal);
    case ClothCollisionShapeKind::Convex:
        ROCKS_ASSERT(convex != nullptr);
        return ClothPhiConvex(*convex, point, normal);
    }

    ROCKS_ASSERT(false);
    return 0.0;
}

} // namespace rocks::cloth_solver
