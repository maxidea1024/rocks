#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 가상 텍스처 pass의 상수와 자원이다(Docs/Design/VirtualTexture 4.2절, 6.3절, 6.5절). 셰이더 원문은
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

// 페이지를 그리는 VS와 PS의 상수다(머티리얼 타입 RuntimeVirtualTextureVertex·Pixel). 메시 pass의
// 파라미터에 더한다. 타일마다 하나다.
ROCKS_SHADER_PARAMETERS(Name = "RuntimeVirtualTexturePass")
struct alignas(16) RuntimeVirtualTexturePassConstants {
    // 에셋의 customMaterialData다. 노드 RuntimeVirtualTextureCustomData가 읽는다.
    shader::ShaderFloat4 runtimeVirtualTextureCustomData;
    // 이 페이지의 texel 하나의 세계 크기 xy(cm), level, 가장 높은 level이다.
    shader::ShaderFloat4 runtimeVirtualTexturePage;
    // 1 ÷ 볼륨의 높이 범위(cm, 범위는 1 이상으로 본다), 가장 낮은 높이(cm), 0, 0이다.
    shader::ShaderFloat4 runtimeVirtualTextureHeight;
};

// 화면이 원한 페이지를 적는 머티리얼 pass의 상수다(7.8절). view마다 하나이고, 0으로 채우면 적지
// 않는다. 만드는 쪽은 Renderer/VirtualTextureSampling.h의 MakeVirtualTextureFeedbackConstants, 푸는
// 쪽은 /Engine/Private/VirtualTexture/VirtualTextureFeedback.rsh다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualTextureFeedback")
struct alignas(16) VirtualTextureFeedbackConstants {
    // 화면 타일의 한 변, 이 프레임에 적는 픽셀의 타일 안 자리 xy, 모든 자리를 지난 횟수다.
    shader::ShaderUint4 virtualTextureFeedbackSelection;
    // view의 첫 줄, 프레임 번호의 아래 32 bit, 0, 0이다.
    shader::ShaderUint4 virtualTextureFeedbackPlace;
};

// 그린 페이지의 격자다. 압축 CS와 정리 CS의 파라미터가 이름 pageTargets로 포함한다(HLSL 이름은
// pageTargets_target0이다). 종류가 쓰지 않는 target은 비운다(6.3절의 표).
ROCKS_SHADER_PARAMETERS()
struct alignas(16) RuntimeVirtualTextureTargetResources {
    GraphTextureParameter<shader::ShaderTexture2D<>> target0;
    GraphTextureParameter<shader::ShaderTexture2D<>> target1;
    GraphTextureParameter<shader::ShaderTexture2D<>> target2;
};

// 압축 CS의 입력과 출력이다. texel 하나가 4 × 4 블록 하나다. 8 byte 블록인 layer는
// smallBlocks(종류마다 많아야 하나다), 16 byte 블록인 layer는 그 번호의 largeBlocks다. 종류가 쓰지
// 않는 것은 비운다.
ROCKS_SHADER_PARAMETERS(Name = "RuntimeVirtualTextureCompress")
struct alignas(16) RuntimeVirtualTextureCompressParameters {
    RuntimeVirtualTextureTargetResources pageTargets;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba16ui>>
        runtimeVirtualTextureSmallBlocks;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba32ui>>
        runtimeVirtualTextureLargeBlocks0;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba32ui>>
        runtimeVirtualTextureLargeBlocks1;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba32ui>>
        runtimeVirtualTextureLargeBlocks2;
};

// 정리 CS의 입력과 출력이다. 번호가 풀의 layer다. 종류에 없는 layer는 비운다.
ROCKS_SHADER_PARAMETERS(Name = "RuntimeVirtualTexturePack")
struct alignas(16) RuntimeVirtualTexturePackParameters {
    RuntimeVirtualTextureTargetResources pageTargets;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        runtimeVirtualTextureLayer0;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        runtimeVirtualTextureLayer1;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        runtimeVirtualTextureLayer2;
};

} // namespace rocks::render
