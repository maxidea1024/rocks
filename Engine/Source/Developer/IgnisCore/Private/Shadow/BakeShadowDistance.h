#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 거리장이 값을 0–1로 펴는 거리(cm)다. 경계에서 이만큼 떨어지면 1이나 0이다(UE
// MaxTransitionDistanceWorldSpace).
inline constexpr float BakeShadowTransitionDistance = 50.0f;

// 보이는 texel이 이 비의 역수보다 적으면 광원이 무관하다(UE MinUnoccludedFraction 0.0005).
inline constexpr usize BakeShadowUnoccludedDivisor = 2000;

// 거리장 하나의 일을 texel마다 몇으로 세는지다(14.11.4절의 16). 저해상도 광선·고해상도
// 광선·퍼뜨리기로 나눈다.
inline constexpr uint64 BakeShadowLowWork = 4;
inline constexpr uint64 BakeShadowHighWork = 8;
inline constexpr uint64 BakeShadowSpreadWork = 4;
inline constexpr uint64 BakeShadowFieldWork =
    BakeShadowLowWork + BakeShadowHighWork + BakeShadowSpreadWork;

} // namespace rocks::ignis
