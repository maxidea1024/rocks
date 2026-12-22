#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 톤 매핑 LUT pass의 상수와 자원이다(Docs/Design/Renderer 51.8절 PP5). 셰이더 원문은
// /Engine/Private/PostProcess/Color/다. 빌드가 ColorShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/PostColorGpu다.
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
    // LUT 한 변, 신호(0 sRGB·1 PQ), 0, 0이다.
    shader::ShaderInt4 acesLutOptions;
};

} // namespace rocks::render
