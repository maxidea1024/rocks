#pragma once

#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightmapTexelMark.h>

namespace rocks::render {

// 편집 보기 모드 Lightmap Texels가 상태마다 칠하는 색이다(선형 — Docs/Design/Ignis 14.19.6절).
// 셰이더 BasePass/LightmapDensityColor.rsh의 LightmapTexelMarkColors와 같다. 범례와 장면 시험이
// 쓴다. 화면에서는 texel 격자의 밝기(1과 0.7)를 곱한다. 라이트맵을 받지 않는 물체는
// LightmapDensityUnmappedColor(LightmapDensitySettings.h)다.
//
// 사용 예:
//   const Vec3 color =
//   LightmapTexelMarkColors[static_cast<uint32>(RenderLightmapTexelMark::Valid)];
inline constexpr Vec3 LightmapTexelMarkColors[RenderLightmapTexelMarkCount] = {
    // Outside(자홍)와 Empty(파랑)다.
    Vec3{1.0f, 0.0f, 1.0f},
    Vec3{0.0f, 0.0f, 1.0f},
    // Valid(초록)와 Invalid(빨강)다.
    Vec3{0.0f, 1.0f, 0.0f},
    Vec3{1.0f, 0.0f, 0.0f},
    // Border(회색)와 Unknown(흰색)이다.
    Vec3{0.5f, 0.5f, 0.5f},
    Vec3{1.0f, 1.0f, 1.0f},
};

} // namespace rocks::render
