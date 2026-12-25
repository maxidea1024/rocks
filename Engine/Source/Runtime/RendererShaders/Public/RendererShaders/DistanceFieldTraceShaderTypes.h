#pragma once

#include <ShaderCore/ShaderType.h>

// 거리장 추적 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 37.5d절 RD2c). 원문은
// /Engine/Private/DistanceField/ 아래 같은 이름의 .rsf, 파라미터 구조체는
// RendererShaders/DistanceFieldTraceShaderParameters.h다. OpenGL에는 없다(RDD16).
//
// 사용 예:
//   auto entry = set.FindEntry(render::DistanceFieldVisualizeGlobalComputeType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 추적 대조 CS 둘이다(64 스레드 — 시험·진단): 객체 하나의 거리장, view의 전역 거리장.
ROCKS_SHADER_TYPE_NAME(DistanceFieldTraceSampleComputeType, "DistanceFieldTraceSampleCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldTraceSampleComputeType,
                       "GlobalDistanceFieldTraceSampleCompute");

// 시각화다: 줄인 해상도로 추적하는 CS 둘(전역·메시, 8×8 묶음)과 장면 색에 덮는 PS
// (FullscreenTriangleVertex와 짝)다.
ROCKS_SHADER_TYPE_NAME(DistanceFieldVisualizeGlobalComputeType,
                       "DistanceFieldVisualizeGlobalCompute");
ROCKS_SHADER_TYPE_NAME(DistanceFieldVisualizeMeshComputeType, "DistanceFieldVisualizeMeshCompute");
ROCKS_SHADER_TYPE_NAME(DistanceFieldVisualizeApplyPixelType, "DistanceFieldVisualizeApplyPixel");

// 버퍼·storage 이미지의 이름이다(PipelineBindingNames에 적는다). 거리장 자체의 이름은
// RendererShaderTypes.h에 있다.
inline constexpr char DistanceFieldTraceInputsName[] = "distanceFieldTraceInputs";
inline constexpr char DistanceFieldTraceResultsName[] = "distanceFieldTraceResults";
inline constexpr char GlobalFieldTraceInputsName[] = "globalFieldTraceInputs";
inline constexpr char GlobalFieldTraceResultsName[] = "globalFieldTraceResults";
inline constexpr char DistanceFieldVisualizeOutputName[] = "distanceFieldVisualizeOutput";

} // namespace rocks::render
