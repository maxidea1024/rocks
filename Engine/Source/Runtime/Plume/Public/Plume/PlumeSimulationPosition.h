#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// World cm 원값(double)을 시뮬레이션이 읽는 float 값으로 바꾼다(Docs/Design/Plume/
// 05-ParametersAndData.ko.md 5.5절 — 값 = 원값 − LWC tile 원점). User 저장소와 매개변수 컬렉션
// 값 읽기(12.12.6절)가 같이 쓴다.
//
// 사용 예:
//   const Vec3 simulation = PlumeSimulationPosition(worldPosition, instanceTileOrigin);
//
// world·tileOrigin은 World cm다. 뺄셈은 double로 하고 결과만 float로 줄인다.
constexpr Vec3 PlumeSimulationPosition(const Vec3d& world, const Vec3d& tileOrigin) noexcept {
    return Vec3(static_cast<float>(world.x - tileOrigin.x),
                static_cast<float>(world.y - tileOrigin.y),
                static_cast<float>(world.z - tileOrigin.z));
}

} // namespace rocks
