#pragma once

#include "BakeLightShape.h"

namespace rocks::ignis {

// 길이가 있는 점 광원이다(UE PathTracingCapsuleLight.ush·CapsuleLightSampling.ush). 경계 사각형과
// 경계 원뿔 가운데 입체각이 작은 쪽을 균일하게 고르고, 캡슐과 만나지 않은 방향은 닿지 않은 것이다.
//
// 인자: center는 보는 점에서 광원 중심까지의 벡터, axis는 광원 +Z(단위 벡터), radius·length는
// 광원의 sourceRadius·sourceLength(cm)다.
BakeLightShape SampleBakeCapsule(const Vec3d& center, const Vec3d& axis, double radius,
                                 double length, double u, double v) noexcept;

BakeLightShape EvaluateBakeCapsule(const Vec3d& center, const Vec3d& axis, double radius,
                                   double length, const Vec3d& direction) noexcept;

} // namespace rocks::ignis
