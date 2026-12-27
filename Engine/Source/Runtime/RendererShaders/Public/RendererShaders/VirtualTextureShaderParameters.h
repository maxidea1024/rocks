#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 가상 텍스처 pass의 상수와 자원이다(Docs/Design/VirtualTexture 4.2절). 셰이더 원문은
// /Engine/Private/VirtualTexture/다. 빌드가 VirtualTextureShaderParameters.shaderparams.h(생성
// 테이블)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/VirtualTextureGpu다.
namespace rocks::render {

// 페이지 테이블을 고치는 VS의 자원이다. 고치기마다 페이지 키와 항목 값, uint 둘이다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualTexturePageTable")
struct alignas(16) VirtualTexturePageTableParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pageTableEdits;
};

ROCKS_SHADER_PARAMETERS(Name = "VirtualTexturePageTableRoot", RootConstants)
struct alignas(16) VirtualTexturePageTableConstants {
    // texel → clip의 배율 xy(2 ÷ mip의 폭·높이), 0, 0이다.
    shader::ShaderFloat4 pageTableScale;
    // 고치는 mip, 0, 0, 0이다.
    shader::ShaderUint4 pageTableMip;
};

} // namespace rocks::render
