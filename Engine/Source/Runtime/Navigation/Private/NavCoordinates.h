#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

namespace rocks::navigation {

// Rocks ↔ Recast 좌표 변환이다(Docs/Design/Navigation 1.3절 — UE Unreal2RecastPoint·
// Recast2UnrealPoint). Recast (x, y, z) = (−X, Z, −Y)이고 navmesh 원점을 뺀 상대 좌표를 float로
// 넘긴다 (뺄셈은 double에서 한다 — 결정 ND2). 이 변환은 손잡이를 바꾸므로 삼각형 감김은 호출자가
// 뒤집는다.

// Rocks 월드 점 → 원점 상대 Recast 점.
inline void ToRecastPoint(const Vec3d& point, const Vec3d& origin, float* out) noexcept {
    out[0] = static_cast<float>(-(point.x - origin.x));
    out[1] = static_cast<float>(point.z - origin.z);
    out[2] = static_cast<float>(-(point.y - origin.y));
}

// Rocks 월드 점 → 원점 상대 Recast 점(double — area modifier 칠하기 판정이 double로 한다).
inline void ToRecastPoint(const Vec3d& point, const Vec3d& origin, double* out) noexcept {
    out[0] = -(point.x - origin.x);
    out[1] = point.z - origin.z;
    out[2] = -(point.y - origin.y);
}

// 원점 상대 Recast 점 → Rocks 월드 점.
inline Vec3d FromRecastPoint(const float* point, const Vec3d& origin) noexcept {
    return Vec3d(origin.x - static_cast<double>(point[0]), origin.y - static_cast<double>(point[2]),
                 origin.z + static_cast<double>(point[1]));
}

// Rocks 방향·속도 → Recast 벡터(원점 없음 — crowd 속도).
inline void ToRecastVector(const Vec3d& vector, float* out) noexcept {
    out[0] = static_cast<float>(-vector.x);
    out[1] = static_cast<float>(vector.z);
    out[2] = static_cast<float>(-vector.y);
}

// Recast 벡터 → Rocks 방향·속도.
inline Vec3d FromRecastVector(const float* vector) noexcept {
    return Vec3d(-static_cast<double>(vector[0]), -static_cast<double>(vector[2]),
                 static_cast<double>(vector[1]));
}

// 반 크기 상자 → Recast 반 크기(부호 없이 (X, Z, Y) — UE GetAbs).
inline void ToRecastExtent(const Vec3d& extent, float* out) noexcept {
    out[0] = static_cast<float>(math::Abs(extent.x));
    out[1] = static_cast<float>(math::Abs(extent.z));
    out[2] = static_cast<float>(math::Abs(extent.y));
}

} // namespace rocks::navigation
