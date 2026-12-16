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
        break;
    }
}

double ClothCollisionPhi(const ClothCollisionShape& shape, const Vec3d& point,
                         Vec3d& normal) noexcept {
    switch (shape.kind) {
    case ClothCollisionShapeKind::Sphere:
        return ClothPhiSphere(shape, point, normal);
    case ClothCollisionShapeKind::Capsule:
        return ClothPhiCapsule(shape, point, normal);
    case ClothCollisionShapeKind::TaperedCapsule:
        return ClothPhiTaperedCapsule(shape, point, normal);
    case ClothCollisionShapeKind::Box:
        return ClothPhiBox(shape, point, normal);
    }

    ROCKS_ASSERT(false);
    return 0.0;
}

} // namespace rocks::cloth_solver
