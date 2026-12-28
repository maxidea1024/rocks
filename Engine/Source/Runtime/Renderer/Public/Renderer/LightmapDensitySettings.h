#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// 편집 보기 모드 Lightmap Density의 기준값과 색 참조다(Docs/Design/Ignis 14.19.3절, UE
// LightMapDensityShader.usf). 셰이더 BasePass/LightmapDensityColor.rsh와 같은 식이다.
namespace rocks::render {

// 한 변 밀도(texel ÷ cm)의 기준이다. 최소는 UE 기본값 0으로 고정한다.
struct LightmapDensitySettings {
    // 초록으로 보이는 밀도다(render.lightmap_density.ideal — UE IdealLightMapDensity).
    float ideal = 0.2f;
    // 빨강으로 보이는 밀도다(render.lightmap_density.max — UE MaxLightMapDensity). ideal보다 크다.
    float max = 0.8f;
};

// 라이트맵을 받지 않는 물체와 고른 물체의 색이다(선형).
inline constexpr Vec3 LightmapDensityUnmappedColor{0.65f, 0.65f, 0.25f};
inline constexpr Vec3 LightmapDensitySelectedColor{1.0f, 0.2f, 1.0f};
// 번갈아 놓는 texel 격자의 밝기 평균이다(1과 0.7). 넓은 표면의 평균 색은 참조 색에 이것을 곱한
// 값이다.
inline constexpr float LightmapDensityGridMean = 0.85f;

// 쓸 수 있는 기준값인가다: 유한하고 0 < ideal < max.
ROCKS_RENDERER_API bool
IsValidLightmapDensitySettings(const LightmapDensitySettings& settings) noexcept;

// 한 변 밀도 texelsPerCentimeter(0 이상)인 표면의 색이다. 격자는 곱하지 않는다.
//
// 사용 예(장면 시험):
//   const Vec3 expected =
//       ReferenceLightmapDensityColor(64.0f / 400.0f, settings) * LightmapDensityGridMean;
ROCKS_RENDERER_API Vec3 ReferenceLightmapDensityColor(
    float texelsPerCentimeter, const LightmapDensitySettings& settings) noexcept;

} // namespace rocks::render
