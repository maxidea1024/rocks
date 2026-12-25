#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 거리장 추적 pass의 상수와 자원이다(Docs/Design/Renderer 37.5d절 RD2c). 빌드가
// DistanceFieldTraceShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/DistanceFieldGpu·GlobalDistanceFieldGpu(대조)와 Renderer/DistanceFieldVisualizeGpu다.
namespace rocks::render {

// 객체 추적 대조 CS의 자원이다(엔진 타입 DistanceFieldTraceSampleCompute). 앞의 넷은
// DistanceField/DistanceFieldSceneCommon.rsh가 읽는 이름이고(atlas의 짝 샘플러는 bilinear clamp),
// 뒤의 둘은 광선 입력(48 byte)과 결과(32 byte)인 raw 버퍼다. root 상수는
// DistanceFieldSampleConstants다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldTraceSample")
struct alignas(16) DistanceFieldTraceSampleParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> distanceFieldTraceInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> distanceFieldTraceResults;
};

// 전역 거리장 추적 대조 CS의 자원이다(엔진 타입 GlobalDistanceFieldTraceSampleCompute). 앞의
// 다섯은 DistanceField/GlobalDistanceFieldCommon.rsh가 읽는 이름이고(짝 샘플러는 bilinear clamp),
// 뒤의 둘은 광선 입력(64 byte)과 결과(32 byte)인 raw 버퍼다. root 상수는
// GlobalDistanceFieldSampleConstants다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldTraceSample")
struct alignas(16) GlobalDistanceFieldTraceSampleParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldTraceInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldTraceResults;
};

// 전역 거리장 시각화 CS의 자원이다(엔진 타입 DistanceFieldVisualizeGlobalCompute): 전역 거리장
// 다섯, sky light의 convolved cube(trilinear clamp)와 irradiance SH, 줄인 해상도의 그림이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldVisualizeGlobal")
struct alignas(16) DistanceFieldVisualizeGlobalParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphTextureParameter<shader::ShaderTextureCube<>> visualizeSkyCube;
    GraphTextureParameter<shader::ShaderTexture2D<>> visualizeSkyIrradiance;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        distanceFieldVisualizeOutput;
};

// 객체 거리장 시각화 CS의 자원이다(엔진 타입 DistanceFieldVisualizeMeshCompute): 장면 거리장 넷과
// 위와 같은 하늘·그림이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldVisualizeMesh")
struct alignas(16) DistanceFieldVisualizeMeshParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphTextureParameter<shader::ShaderTextureCube<>> visualizeSkyCube;
    GraphTextureParameter<shader::ShaderTexture2D<>> visualizeSkyIrradiance;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        distanceFieldVisualizeOutput;
};

// 두 시각화 CS의 dispatch별 상수다(32 byte — 셰이더는 DistanceFieldVisualizeRoot.<멤버>):
// visualizeControl = (그림의 폭, 높이, 화면을 줄인 배율, 객체 수), visualizeOptions = (1이면 객체
// 색 없음, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldVisualizeRoot", RootConstants)
struct alignas(16) DistanceFieldVisualizeConstants {
    shader::ShaderUint4 visualizeControl;
    shader::ShaderUint4 visualizeOptions;
};

// 그림을 장면 색에 덮는 PS의 자원이다(엔진 타입 DistanceFieldVisualizeApplyPixel — bilinear
// clamp).
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldVisualizeApply")
struct alignas(16) DistanceFieldVisualizeApplyParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> distanceFieldVisualizeImage;
};

// 그 그리기 상수다(32 byte): applyRect = (view 사각형의 왼쪽 위 xy, 줄인 배율, 0), applyTexture =
// (1 ÷ 그림의 폭·높이, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldVisualizeApplyRoot", RootConstants)
struct alignas(16) DistanceFieldVisualizeApplyConstants {
    shader::ShaderFloat4 applyRect;
    shader::ShaderFloat4 applyTexture;
};

} // namespace rocks::render
