#pragma once

#include "BakeMaterialNoiseMath.h"

#include <MaterialSchema/MaterialDoubleSplit.h>

// Noise·VectorNoise 노드 함수다(Docs/Design/Ignis 14.9.2절 "라이브러리"). 원문
// Engine/Shaders/Private/Material/MaterialNoise.rsh를 연산 순서 그대로 옮긴다. 함수 번호 0–2(LUT
// 함수)는 RenderBase noise 표를 직접 표본한다(BakeMaterialNoiseLut.cpp). 결정적이고 스레드에
// 안전하다(상수 표만 읽는다).
//
// 사용 예:
//   BakeMaterialNoiseSettings settings;
//   settings.function = 3;    // GradientALU
//   const float value = BakeMaterialNoise({x, y, z}, 0.0f, settings);
namespace rocks::bake_material_noise {

// MaterialExpressionNoise의 정적 인자다(IR Library 즉시값 — MaterialIrLibrary.h).
struct BakeMaterialNoiseSettings {
    float scale = 1.0f;
    int32 quality = 1;
    int32 function = 0;
    bool turbulence = false;
    uint32 levels = 1;
    float outputMin = 0.0f;
    float outputMax = 1.0f;
    float levelScale = 2.0f;
    bool tiling = false;
    float repeatSize = 0.0f;
};

// MaterialExpressionNoise(float3 — MaterialNoise.rsh:470–503)다.
ROCKS_IGNIS_API float BakeMaterialNoise(NoiseFloat3 position, float filterWidth,
                                        const BakeMaterialNoiseSettings& settings) noexcept;

// MaterialExpressionNoise(MaterialDouble3 — :506–514). 위치를 tile 안 오프셋으로 낮춘 뒤 float
// 판이다.
ROCKS_IGNIS_API float BakeMaterialNoiseDouble(const material::MaterialDoubleParts (&position)[3],
                                              float filterWidth,
                                              const BakeMaterialNoiseSettings& settings) noexcept;

// MaterialExpressionVectorNoise(:517–541)다.
ROCKS_IGNIS_API NoiseFloat4 BakeMaterialVectorNoise(NoiseFloat3 position, int32 quality,
                                                    int32 function, bool tiling,
                                                    float tileSize) noexcept;

// LUT 함수 셋이다(BakeMaterialNoiseLut.cpp — MaterialNoise.rsh:320–441). RenderBase noise 표를
// 표본한다: 2D는 point·wrap, 3D는 bilinear·wrap(SampleLevel 0).
float NoiseSimplexTex(NoiseFloat3 position) noexcept;
float NoiseGradientTex(NoiseFloat3 position, float repeatSize) noexcept;
float NoisePerlinTex3D(NoiseFloat3 position) noexcept;

// 2D gradient 표의 texel 하나를 uv로 point·wrap 표본한 [−1, 1] 방향이다(시험이 표 byte와 대조).
ROCKS_IGNIS_API NoiseFloat3 NoiseGradientTexel(float u, float v) noexcept;

// 3D 표를 uvw로 bilinear·wrap 표본한 RGBA [0, 1]다(시험이 표 byte와 대조).
ROCKS_IGNIS_API NoiseFloat4 NoiseVolumeSample(NoiseFloat3 uvw) noexcept;

} // namespace rocks::bake_material_noise
