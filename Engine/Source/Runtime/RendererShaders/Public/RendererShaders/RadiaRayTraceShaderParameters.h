#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// Radia의 광선을 하드웨어로 추적하는 CS의 자원이다(Docs/Design/RayScene 5.2절). 빌드가
// RadiaRayTraceShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/RadiaRayTraceParameters.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/RadiaTraceBindings다.
namespace rocks::render {

// 엔진 타입 RadiaProbeRayTraceCompute·RadiaReflectionRayTraceCompute의 자원이다. 앞의 넷이
// 장면이고, 나머지는 RadiaProbeParameters의 같은 이름과 뜻이 같다(셰이더 코드를 함께 쓴다). TLAS를
// 읽지 못하는 형식이 있어 묶음을 나눴다. root 상수는 RadiaProbeConstants다(뜻이 다른 칸은
// Radia/RadiaRayTrace.rsh).
ROCKS_SHADER_PARAMETERS(Name = "RadiaRayTrace")
struct alignas(16) RadiaRayTraceParameters {
    // TLAS, 구획 테이블, 삼각형 테이블, GPU Scene 항목이다(RayTracing/RaySceneCommon.rsh).
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> gpuSceneInstances;
    // 화면의 표면과 지난 장면이다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> gbufferA;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> sceneVelocity;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaClosestHzb;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaPreviousSceneColor;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaPreviousSceneDepth;
    // 놓은 probe와 반사 광선, 남은 광선의 목록이다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbePosition;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaProbeNormal;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaProbePixels;
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> radiaProbeRayInfo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaReflectionRays;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaReflectionRayDepth;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaRemainingCounts;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaRemainingRays;
    // surface cache와 하늘, world probe다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMeshCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaInstances;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceValues;
    GraphTextureParameter<shader::ShaderTextureCube<>> radiaSkyCube;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaWorldProbeTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeCells;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaWorldProbeRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaWorldProbeHitDistance;
    // 쓰는 것이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaProbeRadianceTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        radiaProbeHitsTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        radiaFeedbackTarget;
};

} // namespace rocks::render
