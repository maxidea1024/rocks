#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 렌즈·필름 pass의 상수와 자원이다(Docs/Design/Renderer 51.7절 PP4). 셰이더 원문은
// /Engine/Private/PostProcess/Lens/다. 빌드가 LensShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/PostLensGpu다.
namespace rocks::render {

// tone map PS의 렌즈·필름 효과 상수 블록이다(176 byte). root constant가 아니라 멤버가 셰이더 전역
// 이름이다(그래서 lens 접두). 값은 MakePostLensConstants(Renderer/PostLensGpu.h)가 만든다.
ROCKS_SHADER_PARAMETERS(Name = "PostLens")
struct alignas(16) PostLensConstants {
    // vignette 색 rgb와 모양(VignetteType 값)이다.
    shader::ShaderFloat4 lensVignetteColor;
    // 화면 가운데에서 vignette 가운데까지 x·y(y는 위가 +)와 1 ÷ 크기 x·y다.
    shader::ShaderFloat4 lensVignetteShape;
    // 타원의 부드러움, vignette 텍스처 폭·높이, 0이다.
    shader::ShaderFloat4 lensVignetteOptions;
    // 색수차의 빨강·초록 배율, 시작 거리, 켬(0·1)이다.
    shader::ShaderFloat4 lensFringe;
    // 장면 색 tint rgb, film grain 켬(0·1)이다.
    shader::ShaderFloat4 lensTint;
    // 먼지 mask tint × 세기 ÷ bloom 세기 rgb, 켬(0·1)이다.
    shader::ShaderFloat4 lensDirtTint;
    // 먼지 mask 밉의 폭·높이와 밉 번호, 0이다.
    shader::ShaderFloat4 lensDirtSize;
    // film grain의 어두운·중간·밝은 부분 세기(전체 세기를 곱한 값), 0이다.
    shader::ShaderFloat4 lensGrainIntensity;
    // 어두운 부분이 끝나는 휘도, 밝은 부분이 시작·끝나는 휘도, 0이다.
    shader::ShaderFloat4 lensGrainRange;
    // view UV → grain UV의 배율 x·y와 이동 x·y다.
    shader::ShaderFloat4 lensGrainUv;
    // grain 텍스처 폭·높이, texel 수, 0이다.
    shader::ShaderFloat4 lensGrainSize;
};

// film grain 텍스처 합 CS의 자원이다(엔진 타입 FilmGrainReduceCompute): 입력과 8 × 8 texel마다의
// 합(RGBA32Float)이다.
ROCKS_SHADER_PARAMETERS(Name = "FilmGrainReduce")
struct alignas(16) FilmGrainReduceParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> filmGrainReduceSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        filmGrainReduceTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "FilmGrainReduceRoot", RootConstants)
struct alignas(16) FilmGrainReduceConstants {
    // 입력 폭·높이와 출력 폭·높이다.
    shader::ShaderInt4 grainReduceSizes;
};

} // namespace rocks::render
