#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>

namespace rocks::ignis {

// 광원이 점을 비추는 범위 안인지다(Docs/Design/Ignis 14.11.3절). 가림과 표면 방향은 보지 않는다.
// 정적 그림자 texel의 덮음을 정한다.
//
// - Directional: 늘 참. Point: 감쇠 반지름 안. Spot: 그에 더해 바깥 원뿔 안. Rect: 그에 더해 광원
//   앞쪽(UE FRectLight::AffectsBounds).
ROCKS_IGNISCORE_API bool DoesBakeLightReach(const BakeLightEmitter& emitter,
                                            const Vec3& point) noexcept;

} // namespace rocks::ignis
