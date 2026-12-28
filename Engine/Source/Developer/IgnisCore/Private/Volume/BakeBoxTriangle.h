#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 삼각형과 축에 나란한 상자가 겹치는지다(닿은 것도 겹침 — UE AdaptiveVolumetricLightmap.cpp
// IntersectTriangleAndAABB와 같은 분리축 13개). half는 상자의 반 크기다.
bool DoesBakeTriangleReachBox(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& center,
                              const Vec3d& half) noexcept;

} // namespace rocks::ignis
