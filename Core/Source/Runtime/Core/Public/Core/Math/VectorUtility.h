#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

// 이동·카메라가 쓰는 벡터 보조 함수다(UE FVector·FMath 대응 — Docs/Design/EngineRuntime 26.2절).
// 좌표·회전 규약은 UE 5.8과 같다(왼손 +X 전방·+Z 위, 각은 도).
namespace rocks::math {

// ClampedToMaxSize가 0을 돌려주는 최대 길이 하한이다(UE UE_KINDA_SMALL_NUMBER).
inline constexpr double MinClampedVectorSize = 1.0e-4;

// 길이가 maxSize보다 길면 그 길이로 줄인다(UE GetClampedToMaxSize — Vector.h:1904). maxSize <
// MinClampedVectorSize면 0 벡터다.
template <typename T>
Vector3<T> ClampedToMaxSize(const Vector3<T>& vector, T maxSize) noexcept {
    if (maxSize < static_cast<T>(MinClampedVectorSize)) {
        return Vector3<T>();
    }

    const T lengthSquared = vector.LengthSquared();
    if (lengthSquared > maxSize * maxSize) {
        return vector * (maxSize / Sqrt(lengthSquared));
    }

    return vector;
}

// unitNormal 평면 위로 투영한다: v − (v·n)n(UE FVector::VectorPlaneProject — Vector.h:1416). 법선은
// 단위 벡터여야 한다(0이면 v 그대로).
template <typename T>
constexpr Vector3<T> VectorPlaneProject(const Vector3<T>& vector,
                                        const Vector3<T>& unitNormal) noexcept {
    return vector - unitNormal * Dot(vector, unitNormal);
}

// direction(단위 벡터)에 수직인 축 둘을 찾는다(UE FVector::FindBestAxisVectors — Vector.h:2278).
// axis1은 direction의 z 성분이 가장 크면 +X, 아니면 +Z에서 direction 성분을 뺀 단위 벡터(정규화
// 실패면 0)이고 axis2 = Cross(axis1, direction)이다.
//
// 사용 예:
//   Vec3d up;
//   Vec3d right;
//   math::FindBestAxisVectors(Vec3d(1.0, 0.0, 0.0), up, right); // up = +Z, right = Cross(+Z, +X)
template <typename T>
void FindBestAxisVectors(const Vector3<T>& direction, Vector3<T>& axis1,
                         Vector3<T>& axis2) noexcept {
    const T nx = Abs(direction.x);
    const T ny = Abs(direction.y);
    const T nz = Abs(direction.z);
    const Vector3<T> basis =
        nz > nx && nz > ny ? Vector3<T>(static_cast<T>(1), static_cast<T>(0), static_cast<T>(0))
                           : Vector3<T>(static_cast<T>(0), static_cast<T>(0), static_cast<T>(1));
    axis1 = (basis - direction * Dot(basis, direction)).NormalizedOr(Vector3<T>());
    axis2 = Cross(axis1, direction);
}

// 단위 원뿔(꼭짓점 원점, 축 +X, 길이 1) 가장자리의 점이다(UE CalcConeVert —
// PrimitiveDrawingUtils.cpp:385, ULineBatchComponent::DrawCone과 같은 식). angle1·angle2는
// 세로·가로 전체 각(라디안, 호출자가 (0, π)로 자른다), azimuth는 둘레 각(라디안)이다.
template <typename T>
Vector3<T> ConeVertex(T angle1, T angle2, T azimuth) noexcept {
    const T sinX = Sin(static_cast<T>(0.5) * angle1);
    const T sinY = Sin(static_cast<T>(0.5) * angle2);
    const T sinSqX = sinX * sinX;
    const T sinSqY = sinY * sinY;
    const T phi = Atan2(Sin(azimuth) * sinY, Cos(azimuth) * sinX);
    const T sinPhi = Sin(phi);
    const T cosPhi = Cos(phi);
    const T rSq = sinSqX * sinSqY / (sinSqX * sinPhi * sinPhi + sinSqY * cosPhi * cosPhi);
    const T r = Sqrt(rSq);
    const T sqr = Sqrt(static_cast<T>(1) - rSq);
    return Vector3<T>(static_cast<T>(1) - static_cast<T>(2) * rSq,
                      static_cast<T>(2) * sqr * r * cosPhi, static_cast<T>(2) * sqr * r * sinPhi);
}

// 점을 (origin, unitNormal) 평면 위로 투영한다: p − ((p − origin)·n)n(UE FVector::PointPlaneProject
// — Vector.h:1408).
template <typename T>
constexpr Vector3<T> PointPlaneProject(const Vector3<T>& point, const Vector3<T>& origin,
                                       const Vector3<T>& unitNormal) noexcept {
    return point - unitNormal * Dot(point - origin, unitNormal);
}

// 방향을 바라보는 회전(roll 0)이다(UE FVector::ToOrientationRotator — UnrealMath.cpp:200): yaw =
// atan2(y, x), pitch = atan2(z, √(x² + y²))(도). 0 벡터는 (0, 0, 0)이다.
template <typename T>
Rotator<T> ToOrientationRotator(const Vector3<T>& direction) noexcept {
    const T yaw = RadiansToDegrees(Atan2(direction.y, direction.x));
    const T pitch = RadiansToDegrees(
        Atan2(direction.z, Sqrt(direction.x * direction.x + direction.y * direction.y)));
    return Rotator<T>(pitch, yaw, static_cast<T>(0));
}

// 같은 회전의 quaternion이다(UE FVector::ToOrientationQuat — UnrealMath.cpp:285): 반각 p·y로
// (sin p sin y, −sin p cos y, cos p sin y, cos p cos y).
template <typename T>
Quaternion<T> ToOrientationQuat(const Vector3<T>& direction) noexcept {
    const T yaw = Atan2(direction.y, direction.x);
    const T pitch = Atan2(direction.z, Sqrt(direction.x * direction.x + direction.y * direction.y));
    const T halfPitch = pitch * static_cast<T>(0.5);
    const T halfYaw = yaw * static_cast<T>(0.5);
    const T sinPitch = Sin(halfPitch);
    const T cosPitch = Cos(halfPitch);
    const T sinYaw = Sin(halfYaw);
    const T cosYaw = Cos(halfYaw);
    return Quaternion<T>(sinPitch * sinYaw, -sinPitch * cosYaw, cosPitch * sinYaw,
                         cosPitch * cosYaw);
}

// 단위 벡터 a를 단위 벡터 b로 돌리는 최소 회전이다(UE FQuat::FindBetweenNormals —
// UnrealMath.cpp:1402 FindBetween_Helper): w = 1 + a·b, 축 성분 a × b. 거의 반대 방향(w < 1e-6)이면
// a에 직교하는 축으로 180° 돈다(|a.x|가 가장 크면 a × Y, 아니면 a × −X). 결과는 정규화한다.
//
// 사용 예(중력 공간 → 월드 — Docs/Design/EngineRuntime 35.5절):
//   const Quatd gravityToWorld = math::FindBetweenNormals(Vec3d(0.0, 0.0, 1.0), -gravityDirection);
template <typename T>
Quaternion<T> FindBetweenNormals(const Vector3<T>& a, const Vector3<T>& b) noexcept {
    constexpr T OppositeThreshold = static_cast<T>(1.0e-6);
    T w = static_cast<T>(1) + Dot(a, b);
    Quaternion<T> result;
    if (w >= OppositeThreshold) {
        result =
            Quaternion<T>(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, w);
    } else {
        w = static_cast<T>(0);
        const T x = Abs(a.x);
        const T y = Abs(a.y);
        const T z = Abs(a.z);
        const Vector3<T> basis = (x > y && x > z) ? Vector3<T>(0, 1, 0) : Vector3<T>(-1, 0, 0);
        result = Quaternion<T>(a.y * basis.z - a.z * basis.y, a.z * basis.x - a.x * basis.z,
                               a.x * basis.y - a.y * basis.x, w);
    }

    auto normalized = result.TryNormalize();
    return normalized ? normalized.Value() : Quaternion<T>::Identity();
}

// current 각을 desired 쪽으로 최대 deltaRate도 돈다(UE FMath::FixedTurn — UnrealMath.cpp): 짧은
// 쪽으로 돌고 결과는 [0, 360)으로 감는다. deltaRate 0이면 current, 360 이상이면 desired(둘 다 감은
// 값)다.
//
// 사용 예:
//   math::FixedTurn(350.0, 10.0, 15.0);   // 5 (짧은 쪽 +15)
template <typename T>
T FixedTurn(T current, T desired, T deltaRate) noexcept {
    constexpr T FullTurn = static_cast<T>(360);
    constexpr T HalfTurn = static_cast<T>(180);
    if (deltaRate == static_cast<T>(0)) {
        return Rotator<T>::ClampAxis(current);
    }

    if (deltaRate >= FullTurn) {
        return Rotator<T>::ClampAxis(desired);
    }

    T result = Rotator<T>::ClampAxis(current);
    current = result;
    desired = Rotator<T>::ClampAxis(desired);
    const T rate = Abs(deltaRate);
    if (current > desired) {
        if (current - desired < HalfTurn) {
            result -= Min(current - desired, rate);
        } else {
            result += Min(desired + FullTurn - current, rate);
        }
    } else {
        if (desired - current < HalfTurn) {
            result += Min(desired - current, rate);
        } else {
            result -= Min(current + FullTurn - desired, rate);
        }
    }

    return Rotator<T>::ClampAxis(result);
}

} // namespace rocks::math
