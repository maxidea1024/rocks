#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 톤 매핑 LUT와 색 보정 가시화 pass의 상수와 자원이다(Docs/Design/Renderer 51.8절 PP5). 셰이더
// 원문은 /Engine/Private/PostProcess/Color/다. 빌드가 ColorShaderParameters.shaderparams.h(생성
// 표)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/PostColorGpu와 PostVisualizeColorGradingGpu다.
namespace rocks::render {

// 톤 매핑 LUT CS의 자원이다(엔진 타입 CombineLutCompute): 상수 텍스처(칸은
// Renderer/Private/PostColorValues.h), ACES 출력 변환 LUT, 색 보정 LUT 텍스처 넷(bilinear clamp
// sampler), LUT다. 쓰지 않는 텍스처 자리에는 작은 텍스처를 준다.
ROCKS_SHADER_PARAMETERS(Name = "CombineLut")
struct alignas(16) CombineLutParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> combineLutValues;
    GraphTextureParameter<shader::ShaderTexture3D<>> combineLutInner;
    GraphTextureParameter<shader::ShaderTexture2D<>> combineLutGrading0;
    GraphTextureParameter<shader::ShaderTexture2D<>> combineLutGrading1;
    GraphTextureParameter<shader::ShaderTexture2D<>> combineLutGrading2;
    GraphTextureParameter<shader::ShaderTexture2D<>> combineLutGrading3;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        combineLutTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "CombineLutRoot", RootConstants)
struct alignas(16) CombineLutConstants {
    // LUT 한 변, 칸 간격(0 로그·1 PQ), 톤 매핑 방식(0 filmic·1 ACES), LUT 텍스처 수다.
    shader::ShaderInt4 combineLutOptions;
};

// ACES 출력 변환 LUT CS의 자원이다(엔진 타입 AcesOutputLut1Compute·AcesOutputLut2Compute): 상수
// 텍스처, 색상마다의 표(AcesTransformTables — 1.3은 읽지 않는다), LUT다.
ROCKS_SHADER_PARAMETERS(Name = "AcesOutputLut")
struct alignas(16) AcesOutputLutParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> acesLutValues;
    GraphTextureParameter<shader::ShaderTexture2D<>> acesLutTables;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        acesLutTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "AcesOutputLutRoot", RootConstants)
struct alignas(16) AcesOutputLutConstants {
    // LUT 한 변, 신호(0 sRGB·1 PQ), 칸의 색(0 장면 색·1 SDR로 톤 매핑한 색 — 2.0만), 0이다.
    shader::ShaderInt4 acesLutOptions;
};

// 색 보정 가시화의 칸 세기 CS 자원이다(엔진 타입 VisualizeColorGradingBinCompute — 51.8.7절 PP5b):
// tone map 뒤 부호화 색과 칸 버퍼(배치는 PostProcess/Color/ColorScopes.rsh)다.
ROCKS_SHADER_PARAMETERS(Name = "VisualizeColorGradingBin")
struct alignas(16) VisualizeColorGradingBinParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> scopeBinColor;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> scopeBinCounts;
};

ROCKS_SHADER_PARAMETERS(Name = "VisualizeColorGradingBinRoot", RootConstants)
struct alignas(16) VisualizeColorGradingBinConstants {
    // 화면 폭·높이, parade 열 수, 열 하나가 평균하는 픽셀 열 수다.
    shader::ShaderInt4 scopeBinSizes;
};

// 색 보정 가시화의 그리기 CS 자원이다(엔진 타입 VisualizeColorGradingDrawCompute).
ROCKS_SHADER_PARAMETERS(Name = "VisualizeColorGradingDraw")
struct alignas(16) VisualizeColorGradingDrawParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> scopeDrawColor;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> scopeDrawCounts;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        scopeDrawTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "VisualizeColorGradingDrawRoot", RootConstants)
struct alignas(16) VisualizeColorGradingDrawConstants {
    // 화면 폭·높이, parade 열 수, parade 눈금 판의 폭이다.
    shader::ShaderInt4 scopeDrawSizes;
    // parade 왼쪽 위 x·y와 폭·높이다.
    shader::ShaderInt4 scopeDrawParade;
    // vector scope 왼쪽 위 x·y, 한 변, 0이다.
    shader::ShaderInt4 scopeDrawVector;
    // histogram 왼쪽 위 x·y와 폭·높이다.
    shader::ShaderInt4 scopeDrawHistogram;
};

} // namespace rocks::render
