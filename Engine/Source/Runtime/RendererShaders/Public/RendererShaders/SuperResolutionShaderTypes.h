#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// temporal super resolution의 엔진 CS 타입 이름이다(Docs/Design/Renderer 54.2절 TS2). 원문은
// /Engine/Private/PostProcess/SuperResolution/이고 GLES 형식에서는 컴파일하지 않는다(storage image
// 다섯 개와 R8·R16Float image 형식이 필요하다). 파라미터 구조체는
// RendererShaders/SuperResolutionShaderParameters.h다.
//
// 사용 예(어댑터):
//   const shader::ShaderTypeName& type = render::SuperResolutionUpdateHistoryComputeType;
//   const uint32 permutation = (alpha ? render::SuperResolutionAlphaPermutation : 0) |
//                              (writeOutput ? render::SuperResolutionWriteOutputPermutation : 0);
namespace rocks::render {

// 넣는 순서다. DetectThinGeometry·MeasureFlicker·RejectShading은 32 × 32 타일, 나머지는 8 × 8
// 묶음이다.
ROCKS_SHADER_TYPE_NAME(SuperResolutionDilateVelocityComputeType,
                       "SuperResolutionDilateVelocityCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionDecimateHistoryComputeType,
                       "SuperResolutionDecimateHistoryCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionDetectThinGeometryComputeType,
                       "SuperResolutionDetectThinGeometryCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionMeasureFlickerComputeType,
                       "SuperResolutionMeasureFlickerCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionRejectShadingComputeType,
                       "SuperResolutionRejectShadingCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionSpatialAntiAliasingComputeType,
                       "SuperResolutionSpatialAntiAliasingCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionUpdateHistoryComputeType,
                       "SuperResolutionUpdateHistoryCompute");
ROCKS_SHADER_TYPE_NAME(SuperResolutionResolveHistoryComputeType,
                       "SuperResolutionResolveHistoryCompute");
// 가시화다(54.9절).
ROCKS_SHADER_TYPE_NAME(SuperResolutionVisualizeComputeType, "SuperResolutionVisualizeCompute");

// 순열 차원 이름이다. DilateVelocity는 (재투영 field), DecimateHistory는 (알파, 깜박임,
// 되살리기), MeasureFlicker는 (가는 물체), RejectShading은 (알파, 깜박임, 되살리기, 가는 물체),
// UpdateHistory는 (알파, 출력 쓰기), Visualize는 (깜박임만 그림) 순서다.
inline constexpr char SuperResolutionAlphaDimension[] = "SUPER_RESOLUTION_ALPHA";
inline constexpr char SuperResolutionFlickerDimension[] = "SUPER_RESOLUTION_FLICKER";
inline constexpr char SuperResolutionResurrectionDimension[] = "SUPER_RESOLUTION_RESURRECTION";
inline constexpr char SuperResolutionWriteOutputDimension[] = "SUPER_RESOLUTION_WRITE_OUTPUT";
inline constexpr char SuperResolutionFieldDimension[] = "SUPER_RESOLUTION_FIELD";
inline constexpr char SuperResolutionThinDimension[] = "SUPER_RESOLUTION_THIN";

// 그 차원이 켜진 순열 번호의 bit다.
inline constexpr uint32 SuperResolutionAlphaPermutation = 1;
inline constexpr uint32 SuperResolutionFlickerPermutation = 2;
inline constexpr uint32 SuperResolutionResurrectionPermutation = 4;
inline constexpr uint32 SuperResolutionWriteOutputPermutation = 2;
inline constexpr uint32 SuperResolutionFieldPermutation = 1;
inline constexpr uint32 SuperResolutionThinFlickerPermutation = 1;
inline constexpr uint32 SuperResolutionThinRejectPermutation = 8;
inline constexpr uint32 SuperResolutionVisualizeFlickerPermutation = 1;

} // namespace rocks::render
