#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

// 구 전체를 정사각형 하나에 넓이가 같게 펴는 대응이다(Clarberg 2008 정팔면체 등면적 — UE
// MonteCarlo.ush EquiAreaSphericalMapping). 텍셀마다 입체각이 같아 하늘 맵 고르기의 pdf가 텍셀 값에
// 비례한다. 가운데가 +X다(UE 하늘 맵과 같은 축 순서).
namespace rocks::ignis {

// uv([0, 1]²)가 가리키는 단위 벡터다.
ROCKS_IGNISCORE_API Vec3d BakeSkyDirection(const Vec2d& uv) noexcept;

// 단위 벡터 direction의 uv다. BakeSkyDirection의 역이다.
ROCKS_IGNISCORE_API Vec2d BakeSkyUv(const Vec3d& direction) noexcept;

} // namespace rocks::ignis
