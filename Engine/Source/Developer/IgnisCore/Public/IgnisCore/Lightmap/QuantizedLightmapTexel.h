#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 양자화한 라이트맵 texel이다(Docs/Design/Ignis 9.1·9.4절 — UE Lightmass
// FQuantizedLightSampleData). 채널은 셰이더가 읽는 순서(r, g, b, a)이고 atlas byte로 옮길 때 BGRA8
// 순서로 쓴다(IG7).
//
// - coverage: 덮인 texel 255, 아니면 0.
// - coefficients: HQ 0(√U, √V, √W, LogL)·1(Dx, Dy, Dz, LogL 잔차), LQ 2(LogR, LogG, LogB,
//   255)·3(Dx, Dy, Dz, 255).
// - skyOcclusion: bent normal 방향 × 0.5 + 0.5, a = √길이.
// - aoMaterialMask: √mask.
struct QuantizedLightmapTexel {
    uint8 coverage = 0;
    Color coefficients[LightmapCoefficientCount];
    Color skyOcclusion;
    uint8 aoMaterialMask = 0;
};

} // namespace rocks::ignis
