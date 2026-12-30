#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>
#include <IgnisCore/Estimate/BakeLightTarget.h>

namespace rocks::ignis {

// 점에서 본 광원의 대표점이다(Docs/Design/Ignis 14.11.6절 — UE LightCenterPosition). 정적 그림자
// 거리장은 이 점까지의 가림 하나로 texel이 빛을 받는지 정한다.
//
// - Directional: 방향. 길이가 없는 Point·Spot: 위치.
// - 길이가 있는 Point·Spot: 광원 선분에서 point와 가장 가까운 점. normal 반구로 자른다.
// - Rect: 가장 가까운 점과 그 반대점으로 가는 두 방향의 이등분선이 광원 면과 만나는 점.
//
// 인자: normal은 표면의 단위 기하 법선이다.
ROCKS_IGNISCORE_API BakeLightTarget BakeLightCenter(const BakeLightEmitter& emitter,
                                                    const Vec3& point, const Vec3& normal) noexcept;

} // namespace rocks::ignis
