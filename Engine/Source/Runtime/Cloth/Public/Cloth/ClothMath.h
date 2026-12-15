#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <DeterministicMath/DeterministicMath.h>

// UE Core 수학 함수를 같은 식·같은 정밀도로 옮긴 것이다(Docs/Design/ClothSimulation 8.6·9장 —
// 쿠킹과 solver가 같이 쓴다). Core 수학과 식이 다를 수 있는 함수(정규화
// 허용치·평면·최근접점·무게중심)는 여기 것만 쓴다. 원본:
// Core/Public/Math/Vector.h(GetSafeNormal·Normalize·FindBestAxisVectors), Plane.h(TPlane(A, B, C)·
// PlaneDot·PointPlaneProject), Core/Private/Math/UnrealMath.cpp(ClosestPointOnTriangleToPoint·
// ClosestPointOnSegment·ComputeBarycentricTri), UnrealPlatformMathSSE.h(InvSqrt = 1 / sqrt).
namespace rocks::cloth_math {

// UE UE_SMALL_NUMBER(float 1e-8f)·UE_KINDA_SMALL_NUMBER(1e-4f)·UE_DOUBLE_SMALL_NUMBER(1e-8)다.
// double 함수의 기본 허용치도 float 1e-8f를 double로 바꾼 값이다(UE 기본 인자 그대로).
inline constexpr float SmallNumber = 1.0e-8f;
inline constexpr float KindaSmallNumber = 1.0e-4f;
inline constexpr double DoubleSmallNumber = 1.0e-8;

template <typename T>
Vector3<T> Sub(const Vector3<T>& a, const Vector3<T>& b) noexcept {
    return Vector3<T>(a.x - b.x, a.y - b.y, a.z - b.z);
}

template <typename T>
Vector3<T> Add(const Vector3<T>& a, const Vector3<T>& b) noexcept {
    return Vector3<T>(a.x + b.x, a.y + b.y, a.z + b.z);
}

template <typename T>
Vector3<T> Scale(const Vector3<T>& a, T scale) noexcept {
    return Vector3<T>(a.x * scale, a.y * scale, a.z * scale);
}

// UE operator^·operator|는 Core Cross·Dot(같은 식·같은 누적 순서)를 그대로 쓴다.

template <typename T>
T SizeSquared(const Vector3<T>& a) noexcept {
    return a.x * a.x + a.y * a.y + a.z * a.z;
}

template <typename T>
T Size(const Vector3<T>& a) noexcept {
    return math::Sqrt(SizeSquared(a));
}

// UE FVector::Distance(V1, V2) = Sqrt((V2 − V1)²) — 성분마다 V2 − V1.
template <typename T>
T Distance(const Vector3<T>& v1, const Vector3<T>& v2) noexcept {
    const T x = v2.x - v1.x;
    const T y = v2.y - v1.y;
    const T z = v2.z - v1.z;
    return math::Sqrt(x * x + y * y + z * z);
}

inline Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

inline Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// UE InvSqrt(SSE): 1 / sqrt.
template <typename T>
T InvSqrt(T value) noexcept {
    return static_cast<T>(1) / math::Sqrt(value);
}

// UE TVector::GetSafeNormal(Tolerance = UE_SMALL_NUMBER, ResultIfZero = 0): 제곱합이 정확히 1이면
// 그대로, 허용치 미만이면 0 벡터.
template <typename T>
Vector3<T> GetSafeNormal(const Vector3<T>& value) noexcept {
    const T squareSum = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squareSum == static_cast<T>(1)) {
        return value;
    }

    if (squareSum < static_cast<T>(SmallNumber)) {
        return Vector3<T>(0, 0, 0);
    }

    const T scale = InvSqrt(squareSum);
    return Vector3<T>(value.x * scale, value.y * scale, value.z * scale);
}

// UE TVector::Normalize(Tolerance = UE_SMALL_NUMBER): 제곱합이 허용치보다 클 때만 바꾸고 참.
template <typename T>
bool Normalize(Vector3<T>& value) noexcept {
    const T squareSum = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squareSum > static_cast<T>(SmallNumber)) {
        const T scale = InvSqrt(squareSum);
        value.x *= scale;
        value.y *= scale;
        value.z *= scale;
        return true;
    }

    return false;
}

// UE TPlane(법선 xyz, w)다.
template <typename T>
struct Plane {
    Vector3<T> normal;
    T w = 0;
};

// UE TPlane(A, B, C): 법선 = ((B − A) ^ (C − A)).GetSafeNormal(), W = A | 법선.
template <typename T>
Plane<T> PlaneFromPoints(const Vector3<T>& a, const Vector3<T>& b, const Vector3<T>& c) noexcept {
    Plane<T> plane;
    plane.normal = GetSafeNormal(Cross(Sub(b, a), Sub(c, a)));
    plane.w = Dot(a, plane.normal);
    return plane;
}

// UE TPlane(InBase, InNormal): 법선은 그대로(정규화 없음), W = InBase | InNormal.
template <typename T>
Plane<T> PlaneFromBaseNormal(const Vector3<T>& base, const Vector3<T>& normal) noexcept {
    Plane<T> plane;
    plane.normal = normal;
    plane.w = Dot(base, normal);
    return plane;
}

// UE TPlane::PlaneDot: X·Px + Y·Py + Z·Pz − W.
template <typename T>
T PlaneDot(const Plane<T>& plane, const Vector3<T>& point) noexcept {
    return plane.normal.x * point.x + plane.normal.y * point.y + plane.normal.z * point.z - plane.w;
}

// UE PointPlaneProject(Point, Plane): Point − PlaneDot(Point) × 법선.
template <typename T>
Vector3<T> PointPlaneProject(const Vector3<T>& point, const Plane<T>& plane) noexcept {
    return Sub(point, Scale(plane.normal, PlaneDot(plane, point)));
}

// UE FMath::ClosestPointOnSegment.
inline Vec3d ClosestPointOnSegment(const Vec3d& point, const Vec3d& start,
                                   const Vec3d& end) noexcept {
    const Vec3d segment = Sub(end, start);
    const Vec3d toPoint = Sub(point, start);
    const double dot1 = Dot(toPoint, segment);
    if (dot1 <= 0) {
        return start;
    }

    const double dot2 = Dot(segment, segment);
    if (dot2 <= dot1) {
        return end;
    }

    return Add(start, Scale(segment, dot1 / dot2));
}

// UE FMath::ClosestPointOnTriangleToPoint(double): 세 변 평면의 반공간 bit로 영역을 고른다.
inline Vec3d ClosestPointOnTriangleToPoint(const Vec3d& point, const Vec3d& a, const Vec3d& b,
                                           const Vec3d& c) noexcept {
    const Vec3d ba = Sub(a, b);
    const Vec3d ac = Sub(c, a);
    const Vec3d cb = Sub(b, c);
    const Vec3d triNormal = Cross(ba, cb);
    const Plane<double> planes[3] = {PlaneFromBaseNormal(b, Cross(triNormal, ba)),
                                     PlaneFromBaseNormal(a, Cross(triNormal, ac)),
                                     PlaneFromBaseNormal(c, Cross(triNormal, cb))};
    int32 mask = 0;
    for (int32 index = 0; index < 3; ++index) {
        if (PlaneDot(planes[index], point) > 0.0) {
            mask |= 1 << index;
        }
    }

    switch (mask) {
    case 0:
        return PointPlaneProject(point, PlaneFromPoints(a, b, c));
    case 1:
        return ClosestPointOnSegment(point, b, a);
    case 2:
        return ClosestPointOnSegment(point, a, c);
    case 3:
        return a;
    case 4:
        return ClosestPointOnSegment(point, b, c);
    case 5:
        return b;
    case 6:
        return c;
    default:
        // UE는 로그만 남기고 점 자체를 돌려준다(세 반공간 모두 — 퇴화 삼각형).
        return point;
    }
}

// UE FMath::ComputeBaryCentric2D(double) = ComputeBarycentricTri(허용치 UE_DOUBLE_SMALL_NUMBER).
// 작은 삼각형이면 (0, 0, 0)이다.
inline Vec3d ComputeBaryCentric2D(const Vec3d& point, const Vec3d& a, const Vec3d& b,
                                  const Vec3d& c) noexcept {
    const Vec3d triNorm = Cross(Sub(b, a), Sub(c, a));
    const double triNormSizeSquared = SizeSquared(triNorm);
    if (triNormSizeSquared <= DoubleSmallNumber) {
        return Vec3d(0, 0, 0);
    }

    const double areaInv = InvSqrt(triNormSizeSquared);
    const Vec3d n = Scale(triNorm, areaInv);
    const double areaPbc = Dot(n, Cross(Sub(b, point), Sub(c, point)));
    const double x = areaPbc * areaInv;
    const double areaPca = Dot(n, Cross(Sub(c, point), Sub(a, point)));
    const double y = areaPca * areaInv;
    return Vec3d(x, y, 1.0 - x - y);
}

// UE TVector<float>::FindBestAxisVectors의 첫 축.
inline Vec3 FindBestAxis(const Vec3& normal) noexcept {
    const float nx = normal.x < 0 ? -normal.x : normal.x;
    const float ny = normal.y < 0 ? -normal.y : normal.y;
    const float nz = normal.z < 0 ? -normal.z : normal.z;
    const Vec3 axis = nz > nx && nz > ny ? Vec3(1, 0, 0) : Vec3(0, 0, 1);
    return GetSafeNormal(Sub(axis, Scale(normal, Dot(axis, normal))));
}

// UE FMath::IsNearlyZero(Value, Tolerance): |Value| ≤ Tolerance.
template <typename T>
bool IsNearlyZero(T value, T tolerance) noexcept {
    return (value < 0 ? -value : value) <= tolerance;
}

} // namespace rocks::cloth_math
