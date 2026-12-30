#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLighting/Volume/VolumeLightmapLayerView.h>

namespace rocks {

// 표본할 볼륨 라이트맵이다(VolumeLightmapData의 byte를 적재한 것 — 칸의 뜻은 그 타입과 같다). 모든
// byte를 빌린다.
//
// - indirection: 칸마다 4 byte(벽돌 x, y, z, 벽돌이 덮는 칸 수)다. x가 가장 빠르고 그다음 y, z다.
// - ambientVector: RG11B10Ufloat, shCoefficients·skyBentNormal: BGRA8Unorm이나 RGBA8Unorm,
//   directionalLightShadowing: R8Unorm이다.
struct VolumeLightmapView {
    Box<double> bounds;
    IntVec3 indirectionDimensions;
    Span<const uint8> indirection;
    int32 brickSize = 0;
    IntVec3 brickDataDimensions;
    VolumeLightmapLayerView ambientVector;
    VolumeLightmapLayerView shCoefficients[VolumeLightmapShLayerCount];
    VolumeLightmapLayerView skyBentNormal;
    VolumeLightmapLayerView directionalLightShadowing;
};

} // namespace rocks
