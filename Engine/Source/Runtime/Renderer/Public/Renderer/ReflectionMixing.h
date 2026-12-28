#pragma once

#include <Base/Types.h>
#include <RenderData/ViewReflectionMixingSettings.h>

// 반사 capture와 구운 조명을 섞는 CPU 식이다(Docs/Design/Renderer 30.6.8절 RS7e3 — UE
// ReflectionEnvironment.cpp GetReflectionEnvironmentRoughnessMixingScaleBiasAndLargestWeight,
// ReflectionEnvironmentShared.ush ComputeMixingWeight). 셰이더
// Lighting/ReflectionCaptures.rsh의 식과 같고, 계수는 광원 데이터의 capture 행 바로 뒤에 올린다.
//
// 사용 예:
//   const ReflectionMixing mixing = MakeReflectionMixing(view.reflectionMixingSettings);
//   const float weight = ReflectionMixingWeight(mixing, irradiance, averageBrightness, roughness);
namespace rocks::render {

// 섞는 정도는 smoothstep(0, 1, saturate(roughness × scale + bias))이고 0이면 capture 그대로다.
struct ReflectionMixing {
    float scale = 0.0f;
    float bias = 0.0f;
    float largestWeight = 1.0f;
};

// 유한하지 않은 값이나 음수 상한이면 이유(정적 문자열), 맞으면 null이다.
ROCKS_RENDERER_API const char*
ValidateReflectionMixingSettings(const ViewReflectionMixingSettings& settings) noexcept;

ROCKS_RENDERER_API ReflectionMixing
MakeReflectionMixing(const ViewReflectionMixingSettings& settings) noexcept;

// capture 색에 곱할 배율이다. indirectIrradiance는 그 화소의 간접 조도, averageBrightness는
// 합성한 capture의 평균 밝기다.
ROCKS_RENDERER_API float ReflectionMixingWeight(const ReflectionMixing& mixing,
                                                float indirectIrradiance, float averageBrightness,
                                                float roughness) noexcept;

} // namespace rocks::render
