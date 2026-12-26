#pragma once

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 지형 component의 렌더 bounds다(Docs/Design/Terrain 3.10.1절 — UE ULandscapeComponent::CalcBounds,
// L/Private/Landscape.cpp:2308–2320). world position offset으로 모양을 바꾸는 머티리얼을 위해 Z를
// 넓힌다.
//
// 사용 예:
//   const TerrainRenderBounds bounds = TerrainRenderBounds::Compute(
//       component.cachedLocalBox, worldTransform, component.negativeZBoundsExtension +
//       proxy.negativeZBoundsExtension, component.positiveZBoundsExtension +
//       proxy.positiveZBoundsExtension);
struct TerrainRenderBounds {
    // local 상자다. 넓힘은 cm이므로 |scale Z|로 나눈 만큼이다(scale Z가 음수면 위·아래가 바뀌고,
    // 0에 가까우면 넓히지 않는다).
    BoxSphereBounds<double> local;
    // world 상자다. 넓히기 전 local 상자를 옮긴 뒤 world Z를 넓힌다(가시성 판정이 쓴다).
    BoxSphereBounds<double> world;

    // negativeZ·positiveZ는 아래·위로 넓힐 cm다(component 값과 proxy 값의 합). 음수면 줄이되 상자가
    // 뒤집히지 않는다.
    ROCKS_TERRAIN_API static TerrainRenderBounds Compute(const Box<double>& localBox,
                                                         const Transform& localToWorld,
                                                         double negativeZ,
                                                         double positiveZ) noexcept;
};

} // namespace rocks
