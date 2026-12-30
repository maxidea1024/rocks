#pragma once

#include <Core/Math/Vector4.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 라이트맵 할당 하나의 양자화 되돌리기다(Docs/Design/Ignis 9.1절 — UE Lightmass
// QuantizeLightSamples의 OutMultiply·OutAdd). LightmapInstanceEntry::scaleVectors·addVectors에
// 그대로 옮긴다(HQ 0·1, LQ 2·3).
struct LightmapQuantization {
    Vec4 scaleVectors[LightmapCoefficientCount];
    Vec4 addVectors[LightmapCoefficientCount];
};

} // namespace rocks::ignis
