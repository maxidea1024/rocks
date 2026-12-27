#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 반투명과 안개가 받는 간접광 볼륨의 상수와 자원이다(Docs/Design/Renderer 37.5p절). 빌드가
// RadiaTranslucencyShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 텍스처의 배치는
// Shared/RadiaTranslucencyLayout.h이고 채우는 쪽은 Renderer/RadiaTranslucencyGpu다.
namespace rocks::render {

// 볼륨을 만드는 CS들의 자원이다. CS마다 저마다 일부만 쓴다. surface cache 둘의 짝 샘플러는 point
// clamp, 나머지는 bilinear clamp다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaTranslucency")
struct alignas(16) RadiaTranslucencyParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaFurthestHzb;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaProbeNoise;
    // 앞 pass가 쓴 볼륨과, 지난 프레임의 볼륨이다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaTranslucencyVolume;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaPreviousTranslucency;
    // 하드웨어 광선 추적의 장면이다(RayTracing/RaySceneCommon.rsh).
    // RadiaTranslucencyRayTraceCompute만 읽는다.
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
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
    // 이 볼륨의 world probe다(Shared/RadiaWorldProbeLayout.h). 없으면 표의 clipmap 수가 0이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaWorldProbeTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeCells;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaWorldProbeRadiance;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaWorldProbeHitDistance;
    // 앞층의 반사(37.5r절 — 장면 버퍼의 자리)다. 옮겨 담는 CS만 읽고, 그때 sceneDepth는 앞층의
    // 깊이다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaFrontLayerReflection;
    // 쓰는 것이다. 칸 표에는 표시하는 CS만 쓴다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaWorldProbeCellsTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiaTranslucencyTarget;
    // 앞층의 view 깊이(cm, 0은 층이 없음)다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        radiaFrontLayerDepthTarget;
};

// 그 상수다(96 byte — 뜻은 Radia/RadiaTranslucencyCommon.rsh).
ROCKS_SHADER_PARAMETERS(Name = "RadiaTranslucencyRoot", RootConstants)
struct alignas(16) RadiaTranslucencyConstants {
    shader::ShaderUint4 translucencyGrid;
    shader::ShaderUint4 translucencyControl;
    shader::ShaderFloat4 translucencyJitter;
    shader::ShaderFloat4 translucencyTrace;
    shader::ShaderFloat4 translucencyLeak;
    shader::ShaderFloat4 translucencyFilter;
};

} // namespace rocks::render
