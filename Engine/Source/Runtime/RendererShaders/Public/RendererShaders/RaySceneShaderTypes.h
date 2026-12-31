#pragma once

#include <ShaderCore/ShaderType.h>

// 광선 추적 장면의 엔진 셰이더 타입 이름이다(Docs/Design/RayScene 4장). 원문은
// /Engine/Private/RayTracing/ 아래 같은 이름의 .rsf, 파라미터 구조체는
// RendererShaders/RaySceneShaderParameters.h다(RayVertexDeformCompute, RayOpacityCompute,
// RayHitSurfaceCompute, RayDecalSurfaceCompute는 머티리얼 셰이더 타입이라 메시 pass 파라미터를
// 쓴다). 모두 ShaderFeatureRayQuery가 필요하므로 하드웨어 광선 추적이 없는 장치에서는 열리지
// 않는다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::RayInstanceFillComputeType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 장면을 만드는 CS 둘이다(64 스레드): 삼각형 테이블, RayInstance 배열.
ROCKS_SHADER_TYPE_NAME(RayTriangleBuildComputeType, "RayTriangleBuildCompute");
ROCKS_SHADER_TYPE_NAME(RayInstanceFillComputeType, "RayInstanceFillCompute");
// 움직이는 메시(skin, morph, 천, WPO)의 정점 위치를 쓰는 머티리얼 CS다(64 스레드 — 4.7절).
ROCKS_SHADER_TYPE_NAME(RayVertexDeformComputeType, "RayVertexDeformCompute");
// 마스크 머티리얼의 불투명도 테이블을 쓰는 머티리얼 CS다(64 스레드 — 8.2절).
ROCKS_SHADER_TYPE_NAME(RayOpacityComputeType, "RayOpacityCompute");
// 히트를 머티리얼 묶음마다 모으는 CS 셋이다(RayHitGather.rsf, 64 스레드 — 8.3.2절).
ROCKS_SHADER_TYPE_NAME(RayHitCountComputeType, "RayHitCountCompute");
ROCKS_SHADER_TYPE_NAME(RayHitPlaceComputeType, "RayHitPlaceCompute");
ROCKS_SHADER_TYPE_NAME(RayHitListComputeType, "RayHitListCompute");
// 묶음 하나의 히트에서 표면을 구하는 머티리얼 CS다(64 스레드 — 8.3.3절).
ROCKS_SHADER_TYPE_NAME(RayHitSurfaceComputeType, "RayHitSurfaceCompute");
// 맞은 자리에 데칼을 쌓을 준비를 하는 CS와, 데칼 하나를 쌓는 DeferredDecal 머티리얼 CS다(64 스레드
// — 10.15.3절).
ROCKS_SHADER_TYPE_NAME(RayDecalPrepareComputeType, "RayDecalPrepareCompute");
ROCKS_SHADER_TYPE_NAME(RayDecalSurfaceComputeType, "RayDecalSurfaceCompute");
// 추적 대조 CS다(64 스레드 — 시험·진단).
ROCKS_SHADER_TYPE_NAME(RaySceneTraceSampleComputeType, "RaySceneTraceSampleCompute");
// 시각화 CS다(8×8 묶음). 그림은 DistanceFieldVisualizeApplyPixel이 덮는다.
ROCKS_SHADER_TYPE_NAME(RaySceneVisualizeComputeType, "RaySceneVisualizeCompute");
// 히트의 표면을 그리는 CS 둘이다(RaySurfaceVisualize.rsf, 8×8 묶음 — 8.3.5절).
ROCKS_SHADER_TYPE_NAME(RayHitTraceViewComputeType, "RayHitTraceViewCompute");
ROCKS_SHADER_TYPE_NAME(RaySurfaceVisualizeComputeType, "RaySurfaceVisualizeCompute");
// 광원 하나의 그림자를 화면 마스크에 쓰는 CS다(8×8 묶음 — 7장).
ROCKS_SHADER_TYPE_NAME(RayShadowTraceComputeType, "RayShadowTraceCompute");
// Polyte로 그린 표면과 대체 메시가 어긋난 크기를 view마다 한 번 구하는 CS다(8×8 묶음 — 7.3.1절).
// Polyte를 쿠킹하는 backend에만 있다.
ROCKS_SHADER_TYPE_NAME(RayShadowSurfaceErrorComputeType, "RayShadowSurfaceErrorCompute");
// 그 잡음을 없애는 CS들이다(8×8 묶음 — 7.5절): 표면 모으기, 신호로 바꾸기, 이웃과 섞기, 지난
// 프레임과 섞기, 마스크 쓰기.
ROCKS_SHADER_TYPE_NAME(RayShadowSurfaceComputeType, "RayShadowSurfaceCompute");
ROCKS_SHADER_TYPE_NAME(RayShadowPrepareComputeType, "RayShadowPrepareCompute");
ROCKS_SHADER_TYPE_NAME(RayShadowFilterComputeType, "RayShadowFilterCompute");
ROCKS_SHADER_TYPE_NAME(RayShadowTemporalComputeType, "RayShadowTemporalCompute");
ROCKS_SHADER_TYPE_NAME(RayShadowResolveComputeType, "RayShadowResolveCompute");

// 자원의 이름이다(PipelineBindingNames에 적는다). 앞의 셋은 장면을 읽는 모든 셰이더가 함께 쓴다
// (RayTracing/RaySceneCommon.rsh).
inline constexpr char RaySceneName[] = "rayScene";
inline constexpr char RayGeometriesName[] = "rayGeometries";
inline constexpr char RayTrianglesName[] = "rayTriangles";
inline constexpr char RayMeshVerticesName[] = "rayMeshVertices";
inline constexpr char RayMeshIndicesName[] = "rayMeshIndices";
inline constexpr char RayTrianglesOutputName[] = "rayTrianglesOutput";
inline constexpr char RayInstanceInputsName[] = "rayInstanceInputs";
inline constexpr char RayGpuSceneInstancesName[] = "gpuSceneInstances";
inline constexpr char RayDeformVerticesName[] = "rayDeformVertices";
inline constexpr char RayDeformRecordsName[] = "rayDeformRecords";
inline constexpr char RayDeformedVerticesName[] = "rayDeformedVertices";
inline constexpr char RayDeformIndicesName[] = "rayDeformIndices";
inline constexpr char RayOpacityOutputName[] = "rayOpacityOutput";
inline constexpr char RayHitsName[] = "rayHits";
inline constexpr char RayHitsOutputName[] = "rayHitsOutput";
inline constexpr char RayHitPlacesName[] = "rayHitPlaces";
inline constexpr char RayHitPlacesOutputName[] = "rayHitPlacesOutput";
inline constexpr char RayHitLightsName[] = "rayHitLights";
inline constexpr char RayHitLightsOutputName[] = "rayHitLightsOutput";
inline constexpr char RayPathsName[] = "rayPaths";
inline constexpr char RayPathsOutputName[] = "rayPathsOutput";
inline constexpr char RayTracedGiSamplesTargetName[] = "rayTracedGiSamplesTarget";
inline constexpr char RayTracedGiRadianceTargetName[] = "rayTracedGiRadianceTarget";
inline constexpr char RayHitListsName[] = "rayHitLists";
inline constexpr char RayHitListsOutputName[] = "rayHitListsOutput";
inline constexpr char RayHitArgumentsOutputName[] = "rayHitArgumentsOutput";
inline constexpr char RaySurfacesName[] = "raySurfaces";
inline constexpr char RaySurfacesOutputName[] = "raySurfacesOutput";
inline constexpr char RayDecalBoxesName[] = "rayDecalBoxes";
inline constexpr char RayDecalArgumentsOutputName[] = "rayDecalArgumentsOutput";
inline constexpr char RayInstancesOutputName[] = "rayInstancesOutput";
inline constexpr char RaySceneTraceInputsName[] = "raySceneTraceInputs";
inline constexpr char RaySceneTraceResultsName[] = "raySceneTraceResults";
inline constexpr char RaySceneVisualizeOutputName[] = "raySceneVisualizeOutput";
inline constexpr char RayShadowLightDataName[] = "rayShadowLightData";
inline constexpr char RayShadowMaskOutputName[] = "rayShadowMaskOutput";
inline constexpr char RayShadowDistanceOutputName[] = "rayShadowDistanceOutput";
inline constexpr char RayShadowSurfaceErrorOutputName[] = "rayShadowSurfaceErrorOutput";
inline constexpr char RayShadowSurfaceOutputName[] = "rayShadowSurfaceOutput";
inline constexpr char RayShadowSignalOutputName[] = "rayShadowSignalOutput";

} // namespace rocks::render
