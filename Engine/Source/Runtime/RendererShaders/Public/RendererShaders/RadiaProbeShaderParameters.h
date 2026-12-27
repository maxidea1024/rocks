#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// Radia 화면 probe와 반사 pass의 상수와 자원이다(Docs/Design/Renderer 37.5m·37.5o절). 빌드가
// RadiaProbeShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 배치는
// Shared/RadiaProbeLayout.h이고 채우는 쪽은 Renderer/RadiaProbeGpu다.
namespace rocks::render {

// probe를 놓고 추적하고 모으는 CS들의 자원이다(엔진 타입 RadiaProbePlaceCompute·
// RadiaProbeAdaptiveCompute·RadiaProbeArgumentsCompute·RadiaProbeRaysCompute·
// RadiaProbeScreenTraceCompute·RadiaProbeCompactCompute·RadiaProbeFieldTraceCompute — 4절,
// RadiaProbeCompositeCompute·RadiaProbeFilterCompute·RadiaProbeIrradianceCompute — 5절,
// RadiaProbeRoughCompute — 37.5o절 4.1,
// RadiaProbeIntegrateCompute·RadiaGatherTemporalCompute — 6절,
// RadiaShortRangeOcclusionCompute — 37.5n절 7, RadiaReflection…Compute 여덟 — 37.5o절 5·6,
// RayTracedGi…Compute 다섯 — Docs/Design/RayScene 9.3절). CS마다
// 저마다 일부만 쓴다. 이름이 …Target인 것은 앞의 같은 자원을 쓰는 view다. 장면 색과 조도의 짝
// 샘플러는 bilinear clamp, surface cache 둘은 point clamp, 거리장은 bilinear clamp다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaProbe")
struct alignas(16) RadiaProbeParameters {
    // 하드웨어 광선 추적의 장면(TLAS, 구획 테이블, 삼각형 테이블 — RayTracing/RaySceneCommon.rsh)과
    // GPU Scene 항목이다. 거리장 대신 광선을 쏘는 CS 셋(RadiaProbeRayTraceCompute·
    // RadiaReflectionRayTraceCompute·RadiaShortRangeRayOcclusionCompute)만 읽는다.
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> gpuSceneInstances;
    // 광선 CS를 나눈 두 단계 사이의 히트 기록, 자리, 빛이다(Docs/Design/RayScene 8.4.2절). 앞
    // 단계가 둘을 쓰고 뒤 단계가 셋을 읽는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitPlaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitLights;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitPlacesOutput;
    // 광선 추적 GI(Docs/Design/RayScene 9.3절)의 첫 광선과 빛, 광선마다의 표본(배치는
    // RayTracing/RayTracedGiReservoir.rsh)이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayPathsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitLightsOutput;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint4>> rayTracedGiSamples;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> rayTracedGiRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint4>>
        rayTracedGiPreviousSamples;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        rayTracedGiPreviousRadiance;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba32ui>>
        rayTracedGiSamplesTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        rayTracedGiRadianceTarget;
    // 화면의 표면이다. Forward+에는 GBuffer가 없다(RadiaProbeFlagGBuffer가 꺼져 있다).
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> gbufferA;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> gbufferB;
    // GBuffer D는 층이 있는 배열이다(30.6.7절 RS7e2b — 0번이 custom data).
    GraphTextureSrvParameter<shader::ShaderTexture2DArray<shader::ShaderFloat4>> gbufferD;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> sceneVelocity;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaClosestHzb;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaFurthestHzb;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaProbeNoise;
    // 놓은 probe다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbePosition;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbeNormal;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaProbeCounts;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaProbePixels;
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> radiaProbeRayInfo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> radiaProbeHits;
    // 추적한 빛이나, 칸마다 모은 빛이다. radiaProbeMoving은 probe마다 움직인 광선의 비율이다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbeRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaProbeMoving;
    // 타일마다 더 놓은 probe와, 법선 방향마다의 조도, 시간 누적 전의 확산 간접광이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaProbeHeaders;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaProbeIrradiance;
    // 거친 반사가 방향마다 읽는, 테두리가 있는 probe의 빛이다(37.5o절 4.1).
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaProbeRough;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaGather;
    // 시간 누적 전의 짧은 거리 AO다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaOcclusion;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaRemainingCounts;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaRemainingRays;
    // 반사를 추적할 타일의 목록과 수, 광선(방향과 원뿔의 반각)과 쏜 픽셀의 깊이, 모은 빛, 누적한
    // 빛과 센 프레임이다(37.5o절 3). 추적한 빛과 맞은 거리는 radiaProbeRadiance와 radiaProbeHits다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaReflectionTiles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaReflectionTileCounts;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaReflectionRays;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaReflectionRayDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaReflectionResolved;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaReflectionAccumulated;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaReflectionFrames;
    // 지난 프레임의 것이다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaPreviousReflection;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaPreviousReflectionFrames;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaPreviousProbePosition;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaPreviousProbeRadiance;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaPreviousSceneColor;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaPreviousSceneDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaPreviousGather;
    // 거리장과 surface cache, 하늘이다. distanceFieldObjectRows는 GPU Scene 행 → 객체 번호다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldObjectRows;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMeshCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaInstances;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceValues;
    GraphTextureParameter<shader::ShaderTextureCube<>> radiaSkyCube;
    // world probe다(37.5n절 — Radia/RadiaWorldProbeSampling.rsh). 없으면 표의 clipmap 수가 0이다.
    // 빛의 짝 샘플러는 bilinear clamp다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaWorldProbeTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeCells;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaWorldProbeRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaWorldProbeHitDistance;
    // 쓰는 것이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        radiaProbePositionTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        radiaProbeNormalTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaProbeCountsTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaProbePixelsTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaProbeHeadersTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaProbeArgumentsTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        radiaProbeRayInfoTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaProbeRadianceTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        radiaProbeHitsTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        radiaProbeMovingTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaProbeIrradianceTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaProbeRoughTarget;
    // 확산 간접광(위에서부터 앞면, 뒷면, 거친 반사, 짧은 거리 AO)과 선형 깊이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaGatherTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        radiaSceneDepthTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaOcclusionTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaReflectionTilesTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaReflectionTileCountsTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaReflectionRaysTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        radiaReflectionRayDepthTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaReflectionResolvedTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaReflectionAccumulatedTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        radiaReflectionFramesTarget;
    // 장면 버퍼 크기의 반사 층이다. SSR과 같은 꼴이다(rgb × 옅어짐, 옅어짐).
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaReflectionLayerTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaRemainingCountsTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaRemainingRaysTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        radiaFeedbackTarget;
};

// 그 상수다(128 byte — 뜻은 Radia/RadiaProbeCommon.rsh와 Radia/RadiaReflectionCommon.rsh).
ROCKS_SHADER_PARAMETERS(Name = "RadiaProbeRoot", RootConstants)
struct alignas(16) RadiaProbeConstants {
    shader::ShaderUint4 probeGrid;
    shader::ShaderUint4 probeTrace;
    shader::ShaderUint4 probeControl;
    shader::ShaderFloat4 probeScreen;
    shader::ShaderFloat4 probePreviousColor;
    shader::ShaderFloat4 probeField;
    shader::ShaderUint4 probeFeedback;
    shader::ShaderFloat4 probeScale;
};

} // namespace rocks::render
