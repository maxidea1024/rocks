#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// Radia world probe 캐시의 상수와 자원이다(Docs/Design/Renderer 37.5n절). 빌드가
// RadiaWorldProbeShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 버퍼의 배치는
// Shared/RadiaWorldProbeLayout.h이고 채우는 쪽은 Renderer/RadiaWorldProbeGpu다.
namespace rocks::render {

// 자리를 정하고(37.5n절 5) 추적하고 섞는(6절) CS들의 자원이다. CS마다 저마다 일부만 쓴다. 이름이
// …Target인 것은 앞의 같은 자원을 쓰는 view다. surface cache 둘의 짝 샘플러는 point clamp, 거리장은
// bilinear clamp다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaWorldProbe")
struct alignas(16) RadiaWorldProbeParameters {
    // 화면 probe다(37.5m절 3).
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbePosition;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaProbeCounts;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaWorldProbeTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeCells;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbePreviousCells;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeWork;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeTraces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeTiles;
    // 섞기 전의 빛과 맞은 거리다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaWorldProbeTracedRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaWorldProbeHitDistance;
    // 하드웨어 광선 추적의 장면이다(RayTracing/RaySceneCommon.rsh).
    // RadiaWorldProbeRayTraceCompute만 읽는다.
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    // 광선 CS를 나눈 두 단계 사이의 히트 기록, 자리, 빛이다(Docs/Design/RayScene 8.4.2절). 앞
    // 단계가 둘을 쓰고 뒤 단계가 셋을 읽는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitPlaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitLights;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitPlacesOutput;
    // 전역 거리장과 surface cache, 하늘이다.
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
    // 쓰는 것이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeCellsTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeStateTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeWorkTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeTracesTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeTilesTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaWorldProbeTracedRadianceTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        radiaWorldProbeHitDistanceTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaWorldProbeRadianceTarget;
};

// 그 상수다(64 byte — 뜻은 Radia/RadiaWorldProbeCommon.rsh).
ROCKS_SHADER_PARAMETERS(Name = "RadiaWorldProbeRoot", RootConstants)
struct alignas(16) RadiaWorldProbeConstants {
    shader::ShaderUint4 worldProbeGrid;
    shader::ShaderUint4 worldProbeUpdate;
    shader::ShaderUint4 worldProbeScreen;
    shader::ShaderFloat4 worldProbeTrace;
};

} // namespace rocks::render
