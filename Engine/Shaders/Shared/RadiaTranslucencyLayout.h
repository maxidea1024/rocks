// 반투명과 안개가 받는 간접광 볼륨의 배치다(Docs/Design/Renderer 37.5p절 3). 채우는 쪽은
// Radia/RadiaTranslucency*.rsf, 읽는 쪽은 Lighting/RadiaTranslucencyLight.rsh, 크기를 정하는 쪽은
// Renderer/RadiaTranslucencyLayout이다.
//
// 볼륨은 slice를 가로로 이은 2D 텍스처다. 칸 (x, y, z)의 texel은 (z × 격자의 폭 + x, y)이고, 밝기 ×
// 방향의 평균은 그보다 격자의 높이만큼 아래에 있다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#define ROCKS_RADIA_FLOAT_CONSTANT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#define ROCKS_RADIA_FLOAT_CONSTANT inline constexpr float
#endif

// slice(깊이 cm) = log2(깊이 × 배율 + 1) × 한 배마다의 slice 수다.
ROCKS_RADIA_FLOAT_CONSTANT RadiaTranslucencyDepthScale = 0.01f;
ROCKS_RADIA_FLOAT_CONSTANT RadiaTranslucencySlicesPerOctave = 4.0f;

// ---- 읽는 쪽에 넘기는 배치: float4 칸 ----
// (격자의 폭, 높이, slice 수, 칸 한 변의 픽셀 수)다. slice 수가 0이면 볼륨이 없다.
ROCKS_RADIA_CONSTANT RadiaTranslucencyInfoGrid = 0u;
// (world probe의 빛이 시작하는 줄, 그 빛이 있으면 1, 앞층의 반사가 시작하는 줄, 그것이 있으면
// 1)이다.
ROCKS_RADIA_CONSTANT RadiaTranslucencyInfoProbes = 1u;
ROCKS_RADIA_CONSTANT RadiaTranslucencyInfoRows = 2u;

// ---- 앞층의 반사(37.5r절): rgb는 노출을 뺀 빛, a는 view 깊이 ÷ 이 값(0은 층이 없음) ----
ROCKS_RADIA_FLOAT_CONSTANT RadiaFrontLayerDepthUnit = 64.0f;
// 깊이의 차가 깊이의 이 비율보다 작으면 같은 표면이다. half의 오차는 이것의 절반이다.
ROCKS_RADIA_FLOAT_CONSTANT RadiaFrontLayerDepthTolerance = 0.0009765625f;

// ---- RadiaTranslucencyRoot.translucencyControl.z의 표지 ----
// 지난 프레임의 볼륨이 있다.
ROCKS_RADIA_CONSTANT RadiaTranslucencyFlagHistory = 1u;
// 반투명의 반사가 읽는 world probe까지 표시한다.
ROCKS_RADIA_CONSTANT RadiaTranslucencyFlagReflections = 2u;

#undef ROCKS_RADIA_CONSTANT
#undef ROCKS_RADIA_FLOAT_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
