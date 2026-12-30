#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 표면 위 시작점을 기하 법선 쪽으로 민 점이다(UE ApplyRayBias — RayTracingCommon.ush:424). 미는
// 거리는 max(2^-8 cm, 16 ulp)이고, ulp는 위치 성분 절댓값과 앞 광선의 거리 가운데 큰 값에서 잰다.
//
// 인자: hitDistance는 position을 만든 광선의 거리(texel 표본점은 0), normal은 단위 벡터다.
//
// 예: ray.origin = OffsetBakeRayOrigin(point.position, 0.0f, point.geometricNormal);
ROCKS_IGNISCORE_API Vec3 OffsetBakeRayOrigin(const Vec3& position, float hitDistance,
                                             const Vec3& normal) noexcept;

} // namespace rocks::ignis
