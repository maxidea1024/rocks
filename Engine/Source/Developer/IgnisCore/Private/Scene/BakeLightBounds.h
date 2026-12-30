#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Scene/BakeLight.h>

#include "BakeBox.h"

// 광원의 영향 범위를 구와 상자로 재는 계산이다(Docs/Design/Ignis 14.11.2·14.11.4절). 결정적
// 부동소수점 상태에서 쓴다.
namespace rocks::ignis {

struct BakeSphere {
    Vec3d center;
    double radius = 0.0;
};

// 광원의 경계 구다. spot은 원뿔의 경계 구, point·rect는 감쇠 반지름의 구다. directional은 끝이
// 없으므로 주지 않는다.
BakeSphere BakeLightSphere(const BakeLight& light) noexcept;

// 두 광원의 영향 범위가 서로의 경계 구에 닿는지다. 위치의 차(나머지까지)로 재므로 장면 원점이
// 달라도 같은 답이다. 막 닿은 두 구도 닿은 것이다. directional은 모든 광원에 닿는다.
bool DoBakeLightsReachEachOther(const BakeLight& left, const BakeLight& right) noexcept;

// 광원이 상자의 일부라도 비출 수 있는지다. 비추는데 거짓인 일은 없다. rect는 앞쪽만 본다.
bool DoesBakeLightReachBox(const BakeLight& light, const BakeBox& box) noexcept;

} // namespace rocks::ignis
