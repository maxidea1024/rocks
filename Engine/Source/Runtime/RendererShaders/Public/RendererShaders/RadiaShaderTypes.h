#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// Radia 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 37장). 원문은 /Engine/Private/Radia/ 아래의
// .rsf, 파라미터 구조체는 RendererShaders/RadiaShaderParameters.h와
// RendererShaders/RadiaLightingShaderParameters.h다. OpenGL에는 없다(전역 거리장과 같다).
//
// 사용 예:
//   auto entry = set.FindEntry(render::RadiaSceneSampleComputeType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 장면 표 대조 CS다(64 스레드 — 시험·진단).
ROCKS_SHADER_TYPE_NAME(RadiaSceneSampleComputeType, "RadiaSceneSampleCompute");

// 카드 배치 시각화의 VS·PS다.
ROCKS_SHADER_TYPE_NAME(RadiaCardPlacementVertexType, "RadiaCardPlacementVertex");
ROCKS_SHADER_TYPE_NAME(RadiaCardPlacementPixelType, "RadiaCardPlacementPixel");

// surface cache 시각화 CS다(37.5j절 5).
ROCKS_SHADER_TYPE_NAME(RadiaVisualizeSceneComputeType, "RadiaVisualizeSceneCompute");

// 카드 캡처의 머티리얼 타입 VS·PS다(37.5g절 3.1 — 불투명·마스크 Surface 머티리얼과 엔진 기본
// 머티리얼, StaticMesh와 Terrain 정점 입력, 묶음 필수 pass 아님). 파라미터는 메시 pass 넷이고
// View는 카드 페이지마다의 것(Renderer/RadiaCardView.h)이다.
ROCKS_SHADER_TYPE_NAME(RadiaCardCaptureVertexType, "RadiaCardCaptureVertex");
ROCKS_SHADER_TYPE_NAME(RadiaCardCapturePixelType, "RadiaCardCapturePixel");
// 맨 앞의 반투명 표면을 GBuffer 꼴로 그리는 메시 pass다(37.5r절 RD9c).
ROCKS_SHADER_TYPE_NAME(RadiaFrontLayerVertexType, "RadiaFrontLayerVertex");
ROCKS_SHADER_TYPE_NAME(RadiaFrontLayerPixelType, "RadiaFrontLayerPixel");

// 캡처한 페이지를 surface cache atlas로 옮기는 VS·PS다.
ROCKS_SHADER_TYPE_NAME(RadiaSurfaceUpdateVertexType, "RadiaSurfaceUpdateVertex");
ROCKS_SHADER_TYPE_NAME(RadiaSurfaceUpdatePixelType, "RadiaSurfaceUpdatePixel");

// surface cache 직접광의 CS들이다(37.5h절). 다시 찍은 페이지의 옛 조명을 읽고 새 자리에 쓰는 둘,
ROCKS_SHADER_TYPE_NAME(RadiaLightingMoveComputeType, "RadiaLightingMoveCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightingPlaceComputeType, "RadiaLightingPlaceCompute");

// 비출 타일을 고르는 셋과 간접 dispatch 인자를 쓰는 하나,
ROCKS_SHADER_TYPE_NAME(RadiaLightingHistogramComputeType, "RadiaLightingHistogramCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightingBucketComputeType, "RadiaLightingBucketCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightingTilesComputeType, "RadiaLightingTilesCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightingArgumentsComputeType, "RadiaLightingArgumentsCompute");

// 타일의 광원, 가려짐, 직접광, 최종 조명을 구하는 넷이다.
ROCKS_SHADER_TYPE_NAME(RadiaTileLightsComputeType, "RadiaTileLightsCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightShadowComputeType, "RadiaLightShadowCompute");
ROCKS_SHADER_TYPE_NAME(RadiaDirectLightingComputeType, "RadiaDirectLightingCompute");
ROCKS_SHADER_TYPE_NAME(RadiaLightingCombineComputeType, "RadiaLightingCombineCompute");
// RadiaLightShadowCompute가 directional 광원에 메시마다의 거리장을 추적하는가다(0·1 — 37.5i절).
inline constexpr char RadiaMeshShadowsDimension[] = "RADIA_MESH_SHADOWS";
// 가려짐을 하드웨어 광선 추적으로 구한다(Docs/Design/RayScene 5.4절). 이름에 Ray가 있는 타입은
// ShaderFeatureRayQuery가 없는 형식에는 없다.
ROCKS_SHADER_TYPE_NAME(RadiaLightRayShadowComputeType, "RadiaLightRayShadowCompute");
// RadiaLightingCombineCompute가 새 간접광을 atlas로 옮기는가다(0·1 — 37.5k절).
inline constexpr char RadiaStoreIndirectDimension[] = "RADIA_STORE_INDIRECT";

// 간접광(radiosity)의 CS들이다(37.5k절): 추적할 view 고르기, 광선, 공간 필터, SH, texel의 조도.
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityTilesComputeType, "RadiaRadiosityTilesCompute");
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityTraceComputeType, "RadiaRadiosityTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityRayTraceComputeType, "RadiaRadiosityRayTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityFilterComputeType, "RadiaRadiosityFilterCompute");
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityProbesComputeType, "RadiaRadiosityProbesCompute");
ROCKS_SHADER_TYPE_NAME(RadiaRadiosityIntegrateComputeType, "RadiaRadiosityIntegrateCompute");

// directional 광원의 그림자 격자를 채우는 셋이다: 객체가 걸치는 타일 묶음, 타일마다의 객체(세기와
// 쓰기), 목록의 자리.
ROCKS_SHADER_TYPE_NAME(RadiaShadowObjectsComputeType, "RadiaShadowObjectsCompute");
ROCKS_SHADER_TYPE_NAME(RadiaShadowTilesComputeType, "RadiaShadowTilesCompute");
ROCKS_SHADER_TYPE_NAME(RadiaShadowOffsetsComputeType, "RadiaShadowOffsetsCompute");

// 화면 probe의 배치와 추적이다(37.5m절 4): 타일마다 놓기, 더 놓기, 간접 인자, 광선 고르기, 화면
// 추적, 남은 광선 모으기, 거리장 추적.
ROCKS_SHADER_TYPE_NAME(RadiaProbePlaceComputeType, "RadiaProbePlaceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeAdaptiveComputeType, "RadiaProbeAdaptiveCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeArgumentsComputeType, "RadiaProbeArgumentsCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeRaysComputeType, "RadiaProbeRaysCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeScreenTraceComputeType, "RadiaProbeScreenTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeCompactComputeType, "RadiaProbeCompactCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeFieldTraceComputeType, "RadiaProbeFieldTraceCompute");
// 거리장 추적을 대신하는 하드웨어 광선 추적이다(Docs/Design/RayScene 5.3절).
// ShaderFeatureRayQuery가 없는 형식에는 없다.
ROCKS_SHADER_TYPE_NAME(RadiaProbeRayTraceComputeType, "RadiaProbeRayTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionRayTraceComputeType, "RadiaReflectionRayTraceCompute");
// 광선을 쏘는 CS 셋(화면 probe, 반사, world probe)의 단계다(Docs/Design/RayScene 8.4.2절). 0은 한
// 번에 추적해 surface cache의 빛을 읽고, 1은 맞은 자리만 적고, 2는 그 자리에서 비춘 빛을 읽어
// 나머지를 한다.
inline constexpr char RadiaRayStageDimension[] = "RADIA_RAY_STAGE";
inline constexpr uint32 RadiaRayStageTrace = 0;
inline constexpr uint32 RadiaRayStageRecord = 1;
inline constexpr uint32 RadiaRayStageResolve = 2;
inline constexpr uint32 RadiaRayStageCount = 3;
// 1과 2 사이에서 맞은 자리의 표면을 비춘다(64 스레드).
ROCKS_SHADER_TYPE_NAME(RadiaRayHitLightingComputeType, "RadiaRayHitLightingCompute");
// 여러 번 튕기는 반사의 히트를 비추고 다음 광선을 고르는가다(0·1 — 8.4.7절).
inline constexpr char RadiaRayPathsDimension[] = "RADIA_RAY_PATHS";
// 고른 다음 광선을 쏜다(64 스레드).
ROCKS_SHADER_TYPE_NAME(RadiaRayBounceTraceComputeType, "RadiaRayBounceTraceCompute");
// 추적한 빛을 칸마다 모으기, 이웃 probe와 섞기, 법선마다의 조도다(37.5m절 5).
ROCKS_SHADER_TYPE_NAME(RadiaProbeCompositeComputeType, "RadiaProbeCompositeCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeFilterComputeType, "RadiaProbeFilterCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeIrradianceComputeType, "RadiaProbeIrradianceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaProbeRoughComputeType, "RadiaProbeRoughCompute");
// 픽셀마다 probe에서 읽기와 시간 누적이다(37.5m절 6).
ROCKS_SHADER_TYPE_NAME(RadiaProbeIntegrateComputeType, "RadiaProbeIntegrateCompute");
ROCKS_SHADER_TYPE_NAME(RadiaGatherTemporalComputeType, "RadiaGatherTemporalCompute");
// 화면의 깊이나 하드웨어 광선 추적으로 찾는 짧은 거리 AO다(37.5n절 7, RayScene 5.4절).
ROCKS_SHADER_TYPE_NAME(RadiaShortRangeOcclusionComputeType, "RadiaShortRangeOcclusionCompute");
ROCKS_SHADER_TYPE_NAME(RadiaShortRangeRayOcclusionComputeType,
                       "RadiaShortRangeRayOcclusionCompute");
// 추적하는 반사(37.5o절 5·6): 타일을 고르고, 광선을 고르고, 화면을 추적하고, 끝나지 않은 광선을
// 모으고, 거리장을 추적하고, 이웃 광선을 모으고, 지난 프레임과 섞고, 흔들리는 픽셀을 이웃과 섞는다.
ROCKS_SHADER_TYPE_NAME(RadiaReflectionTilesComputeType, "RadiaReflectionTilesCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionRaysComputeType, "RadiaReflectionRaysCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionScreenTraceComputeType, "RadiaReflectionScreenTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionCompactComputeType, "RadiaReflectionCompactCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionFieldTraceComputeType, "RadiaReflectionFieldTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionResolveComputeType, "RadiaReflectionResolveCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionTemporalComputeType, "RadiaReflectionTemporalCompute");
ROCKS_SHADER_TYPE_NAME(RadiaReflectionSpatialComputeType, "RadiaReflectionSpatialCompute");
// 화면 probe가 없는 view의 반사가 다음 프레임에 넘기는 선형 깊이다(RayScene 9.2.4절).
ROCKS_SHADER_TYPE_NAME(RadiaSceneDepthComputeType, "RadiaSceneDepthCompute");
// 광선 추적 GI의 CS들이다(RayScene 9.3절): 광선 고르기, 지난 표본과 겨루기, 이웃의 표본과 겨루기,
// 픽셀의 조도, 마지막 섞기. 광선은 RadiaRayBounceTraceCompute가 쏜다.
ROCKS_SHADER_TYPE_NAME(RayTracedGiRaysComputeType, "RayTracedGiRaysCompute");
ROCKS_SHADER_TYPE_NAME(RayTracedGiTemporalComputeType, "RayTracedGiTemporalCompute");
ROCKS_SHADER_TYPE_NAME(RayTracedGiSpatialComputeType, "RayTracedGiSpatialCompute");
ROCKS_SHADER_TYPE_NAME(RayTracedGiIntegrateComputeType, "RayTracedGiIntegrateCompute");
ROCKS_SHADER_TYPE_NAME(RayTracedGiFilterComputeType, "RayTracedGiFilterCompute");
// world probe 캐시의 CS들이다(37.5n절 5·6).
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeMarkComputeType, "RadiaWorldProbeMarkCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeReuseComputeType, "RadiaWorldProbeReuseCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeAllocateComputeType, "RadiaWorldProbeAllocateCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeSettleComputeType, "RadiaWorldProbeSettleCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeRankComputeType, "RadiaWorldProbeRankCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeBudgetComputeType, "RadiaWorldProbeBudgetCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeSelectComputeType, "RadiaWorldProbeSelectCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeTraceComputeType, "RadiaWorldProbeTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeRayTraceComputeType, "RadiaWorldProbeRayTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaWorldProbeFilterComputeType, "RadiaWorldProbeFilterCompute");
// 반투명과 안개가 받는 간접광 볼륨이다(37.5p절 4): world probe에 표시하고, 추적하고, 이웃 칸과
// 섞고, 지난 프레임과 섞고, probe의 빛과 한 텍스처에 담는다.
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyMarkComputeType, "RadiaTranslucencyMarkCompute");
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyTraceComputeType, "RadiaTranslucencyTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyRayTraceComputeType, "RadiaTranslucencyRayTraceCompute");
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyFilterComputeType, "RadiaTranslucencyFilterCompute");
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyTemporalComputeType, "RadiaTranslucencyTemporalCompute");
ROCKS_SHADER_TYPE_NAME(RadiaTranslucencyPackComputeType, "RadiaTranslucencyPackCompute");
// RadiaProbePlaceCompute가 더 놓은 probe를 적는가다(0·1).
inline constexpr char RadiaProbeExtraDimension[] = "RADIA_PROBE_EXTRA";

// 버퍼와 쓰기 텍스처의 이름이다(PipelineBindingNames에 적는다).
inline constexpr char RadiaCardsName[] = "radiaCards";
inline constexpr char RadiaMeshCardsName[] = "radiaMeshCards";
inline constexpr char RadiaPagesName[] = "radiaPages";
inline constexpr char RadiaCardPagesName[] = "radiaCardPages";
inline constexpr char RadiaInstancesName[] = "radiaInstances";
inline constexpr char RadiaHeightfieldsName[] = "radiaHeightfields";
inline constexpr char RadiaSampleInputsName[] = "radiaSampleInputs";
inline constexpr char RadiaSampleResultsName[] = "radiaSampleResults";
inline constexpr char RadiaPlacementCardsName[] = "radiaPlacementCards";
inline constexpr char RadiaSurfacePagesName[] = "radiaSurfacePages";
inline constexpr char RadiaMovePagesName[] = "radiaMovePages";
inline constexpr char RadiaMoveTilesName[] = "radiaMoveTiles";
inline constexpr char RadiaPreviousPagesName[] = "radiaPreviousPages";
inline constexpr char RadiaMovedLightingName[] = "radiaMovedLighting";
inline constexpr char RadiaMovedIndirectName[] = "radiaMovedIndirect";
inline constexpr char RadiaDirectTargetName[] = "radiaDirectTarget";
inline constexpr char RadiaIndirectTargetName[] = "radiaIndirectTarget";
inline constexpr char RadiaFinalTargetName[] = "radiaFinalTarget";
inline constexpr char RadiaPageUpdatesName[] = "radiaPageUpdates";
inline constexpr char RadiaPageUpdateListName[] = "radiaPageUpdateList";
inline constexpr char RadiaLightingViewsName[] = "radiaLightingViews";
inline constexpr char RadiaLightingStateName[] = "radiaLightingState";
inline constexpr char RadiaLightingCountsName[] = "radiaLightingCounts";
inline constexpr char RadiaLightingArgumentsName[] = "radiaLightingArguments";
inline constexpr char RadiaLightingTilesName[] = "radiaLightingTiles";
inline constexpr char RadiaTileListName[] = "radiaTileList";
inline constexpr char RadiaTileLightsName[] = "radiaTileLights";
inline constexpr char RadiaLightTilesName[] = "radiaLightTiles";
inline constexpr char RadiaLightVisibilityName[] = "radiaLightVisibility";
inline constexpr char RadiaShadowStateName[] = "radiaShadowState";
inline constexpr char RadiaShadowBlocksName[] = "radiaShadowBlocks";
inline constexpr char RadiaShadowTilesName[] = "radiaShadowTiles";
inline constexpr char RadiaShadowObjectsName[] = "radiaShadowObjects";
inline constexpr char RadiaShadowTileListName[] = "radiaShadowTileList";
inline constexpr char RadiaShadowObjectListName[] = "radiaShadowObjectList";
inline constexpr char RadiosityCountsName[] = "radiosityCounts";
inline constexpr char RadiosityViewTileListName[] = "radiosityViewTileList";
inline constexpr char RadiosityStateName[] = "radiosityState";
inline constexpr char RadiosityViewTilesName[] = "radiosityViewTiles";
inline constexpr char RadiosityRaysTargetName[] = "radiosityRaysTarget";
inline constexpr char RadiosityFilteredTargetName[] = "radiosityFilteredTarget";
inline constexpr char RadiosityRedTargetName[] = "radiosityRedTarget";
inline constexpr char RadiosityGreenTargetName[] = "radiosityGreenTarget";
inline constexpr char RadiosityBlueTargetName[] = "radiosityBlueTarget";
inline constexpr char RadiaIndirectUpdateTargetName[] = "radiaIndirectUpdateTarget";
inline constexpr char RadiaVisualizeOutputName[] = "radiaVisualizeOutput";
inline constexpr char RadiaFeedbackTargetName[] = "radiaFeedbackTarget";
inline constexpr char RadiaProbeCountsName[] = "radiaProbeCounts";
inline constexpr char RadiaProbePixelsName[] = "radiaProbePixels";
inline constexpr char RadiaProbeHeadersName[] = "radiaProbeHeaders";
inline constexpr char RadiaRemainingCountsName[] = "radiaRemainingCounts";
inline constexpr char RadiaRemainingRaysName[] = "radiaRemainingRays";
inline constexpr char DistanceFieldObjectRowsName[] = "distanceFieldObjectRows";
inline constexpr char RadiaProbePositionTargetName[] = "radiaProbePositionTarget";
inline constexpr char RadiaProbeNormalTargetName[] = "radiaProbeNormalTarget";
inline constexpr char RadiaProbeCountsTargetName[] = "radiaProbeCountsTarget";
inline constexpr char RadiaProbePixelsTargetName[] = "radiaProbePixelsTarget";
inline constexpr char RadiaProbeHeadersTargetName[] = "radiaProbeHeadersTarget";
inline constexpr char RadiaProbeArgumentsTargetName[] = "radiaProbeArgumentsTarget";
inline constexpr char RadiaProbeRayInfoTargetName[] = "radiaProbeRayInfoTarget";
inline constexpr char RadiaProbeRadianceTargetName[] = "radiaProbeRadianceTarget";
inline constexpr char RadiaProbeHitsTargetName[] = "radiaProbeHitsTarget";
inline constexpr char RadiaProbeMovingTargetName[] = "radiaProbeMovingTarget";
inline constexpr char RadiaProbeIrradianceTargetName[] = "radiaProbeIrradianceTarget";
inline constexpr char RadiaProbeRoughTargetName[] = "radiaProbeRoughTarget";
inline constexpr char RadiaGatherTargetName[] = "radiaGatherTarget";
inline constexpr char RadiaSceneDepthTargetName[] = "radiaSceneDepthTarget";
inline constexpr char RadiaOcclusionTargetName[] = "radiaOcclusionTarget";
inline constexpr char RadiaReflectionTilesName[] = "radiaReflectionTiles";
inline constexpr char RadiaReflectionTileCountsName[] = "radiaReflectionTileCounts";
inline constexpr char RadiaReflectionTilesTargetName[] = "radiaReflectionTilesTarget";
inline constexpr char RadiaReflectionTileCountsTargetName[] = "radiaReflectionTileCountsTarget";
inline constexpr char RadiaReflectionRaysTargetName[] = "radiaReflectionRaysTarget";
inline constexpr char RadiaReflectionRayDepthTargetName[] = "radiaReflectionRayDepthTarget";
inline constexpr char RadiaReflectionResolvedTargetName[] = "radiaReflectionResolvedTarget";
inline constexpr char RadiaReflectionAccumulatedTargetName[] = "radiaReflectionAccumulatedTarget";
inline constexpr char RadiaReflectionFramesTargetName[] = "radiaReflectionFramesTarget";
inline constexpr char RadiaReflectionLayerTargetName[] = "radiaReflectionLayerTarget";
inline constexpr char RadiaRemainingCountsTargetName[] = "radiaRemainingCountsTarget";
inline constexpr char RadiaRemainingRaysTargetName[] = "radiaRemainingRaysTarget";
inline constexpr char RadiaWorldProbeTableName[] = "radiaWorldProbeTable";
inline constexpr char RadiaWorldProbeCellsName[] = "radiaWorldProbeCells";
inline constexpr char RadiaWorldProbePreviousCellsName[] = "radiaWorldProbePreviousCells";
inline constexpr char RadiaWorldProbeWorkName[] = "radiaWorldProbeWork";
inline constexpr char RadiaWorldProbeTracesName[] = "radiaWorldProbeTraces";
inline constexpr char RadiaWorldProbeTilesName[] = "radiaWorldProbeTiles";
inline constexpr char RadiaWorldProbeCellsTargetName[] = "radiaWorldProbeCellsTarget";
inline constexpr char RadiaWorldProbeStateTargetName[] = "radiaWorldProbeStateTarget";
inline constexpr char RadiaWorldProbeWorkTargetName[] = "radiaWorldProbeWorkTarget";
inline constexpr char RadiaWorldProbeTracesTargetName[] = "radiaWorldProbeTracesTarget";
inline constexpr char RadiaWorldProbeTilesTargetName[] = "radiaWorldProbeTilesTarget";
inline constexpr char RadiaWorldProbeTracedRadianceTargetName[] =
    "radiaWorldProbeTracedRadianceTarget";
inline constexpr char RadiaWorldProbeHitDistanceTargetName[] = "radiaWorldProbeHitDistanceTarget";
inline constexpr char RadiaWorldProbeRadianceTargetName[] = "radiaWorldProbeRadianceTarget";
inline constexpr char RadiaTranslucencyTargetName[] = "radiaTranslucencyTarget";
inline constexpr char RadiaFrontLayerDepthTargetName[] = "radiaFrontLayerDepthTarget";

} // namespace rocks::render
