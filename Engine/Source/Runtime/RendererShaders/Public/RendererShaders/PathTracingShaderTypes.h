#pragma once

#include <ShaderCore/ShaderType.h>

// 경로 추적의 엔진 셰이더 타입 이름이다(Docs/Design/RayScene 10장). 원문은
// /Engine/Private/PathTracing/ 아래 같은 이름의 .rsf, 파라미터 구조체는
// RendererShaders/PathTracingShaderParameters.h다. 모두 ShaderFeatureRayQuery가 필요하므로
// 하드웨어 광선 추적이 없는 장치에서는 열리지 않는다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::PathTracingTraceComputeType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 표본 하나를 구하는 CS들이다(64 스레드): 카메라 광선, 광선 쏘기, 비추고 다음 광선 고르기, 이력에
// 섞기.
ROCKS_SHADER_TYPE_NAME(PathTracingCameraRaysComputeType, "PathTracingCameraRaysCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingTraceComputeType, "PathTracingTraceCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingShadeComputeType, "PathTracingShadeCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingAccumulateComputeType, "PathTracingAccumulateCompute");
// 표면 아래로 들어간 경로를 나올 때까지 걷게 하는 CS다(64 스레드 — 12.5절).
ROCKS_SHADER_TYPE_NAME(PathTracingSubsurfaceComputeType, "PathTracingSubsurfaceCompute");
// 카메라가 있는 자리의 매질을 구하는 CS들이다(1 스레드 — 10.14.4절): 다음 면 찾기, 그 면의 매질을
// 더하거나 빼기.
ROCKS_SHADER_TYPE_NAME(PathTracingStartMediumTraceComputeType,
                       "PathTracingStartMediumTraceCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingStartMediumGatherComputeType,
                       "PathTracingStartMediumGatherCompute");
// 볼륨을 지나는 광선 위에서 local 광원을 고르는 CS다(64 스레드 — 13.10절).
ROCKS_SHADER_TYPE_NAME(PathTracingSegmentLightsComputeType, "PathTracingSegmentLightsCompute");
// 하늘에서 방향을 고르는 테이블의 마디를 구하는 CS다(64 스레드 — 11.1.1절).
ROCKS_SHADER_TYPE_NAME(PathTracingSkyTableComputeType, "PathTracingSkyTableCompute");
// 적응 표본의 통계를 다음 mip으로 줄이는 CS다(8 × 8 스레드 — 11.4절).
ROCKS_SHADER_TYPE_NAME(PathTracingStatsReduceComputeType, "PathTracingStatsReduceCompute");
// 경로가 지나는 볼륨 구름의 머티리얼 CS 셋이다(64 스레드 — 13.9절). 엔진 집합이 아니라 구름
// 머티리얼에 컴파일된다. 차례로 구름 맵 재기, 히트까지 볼륨 걷기, 빛에 구름의 그림자 곱하기.
ROCKS_SHADER_TYPE_NAME(PathTracingCloudMapComputeType, "PathTracingCloudMapCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingCloudWalkComputeType, "PathTracingCloudWalkCompute");
ROCKS_SHADER_TYPE_NAME(PathTracingCloudShadowComputeType, "PathTracingCloudShadowCompute");
// 쌓은 그림을 장면 색과 깊이에 합치는 PS다(FullscreenTriangleVertex와 짝).
ROCKS_SHADER_TYPE_NAME(PathTracingCompositePixelType, "PathTracingCompositePixel");

// 자원의 이름이다(PipelineBindingNames에 적는다).
inline constexpr char PathTracingLightsName[] = "pathTracingLights";
inline constexpr char PathTracingLightsOutputName[] = "pathTracingLightsOutput";
inline constexpr char PathTracingStartMediumName[] = "pathTracingStartMedium";
inline constexpr char PathTracingStartMediumOutputName[] = "pathTracingStartMediumOutput";
inline constexpr char PathTracingSkyTableName[] = "pathTracingSkyTable";
inline constexpr char PathTracingGlassEnergyName[] = "pathTracingGlassEnergy";
inline constexpr char PathTracingVolumesName[] = "pathTracingVolumes";
inline constexpr char PathTracingGridTopName[] = "pathTracingGridTop";
inline constexpr char PathTracingGridIndirectionName[] = "pathTracingGridIndirection";
inline constexpr char PathTracingGridDensestName[] = "pathTracingGridDensest";
inline constexpr char PathTracingGridExtinctionName[] = "pathTracingGridExtinction";
inline constexpr char PathTracingGridScatteringName[] = "pathTracingGridScattering";
inline constexpr char PathTracingGridEmissionName[] = "pathTracingGridEmission";
inline constexpr char PathTracingCloudMapName[] = "pathTracingCloudMap";
inline constexpr char PathTracingCloudMapOutputName[] = "pathTracingCloudMapOutput";
inline constexpr char PathTracingSkyTableOutputName[] = "pathTracingSkyTableOutput";
inline constexpr char PathTracingColorOutputName[] = "pathTracingColorOutput";
inline constexpr char PathTracingBackgroundOutputName[] = "pathTracingBackgroundOutput";
inline constexpr char PathTracingStatsOutputName[] = "pathTracingStatsOutput";
inline constexpr char PathTracingAlbedoOutputName[] = "pathTracingAlbedoOutput";
inline constexpr char PathTracingNormalOutputName[] = "pathTracingNormalOutput";

} // namespace rocks::render
