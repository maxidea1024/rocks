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

// lens flare 흐리기 VS·PS의 자원이다(엔진 타입 LensFlareBlurVertex·LensFlareBlurPixel): VS가 읽는
// 축소한 장면 색과 PS가 읽는 보케 모양이다. 보케 텍스처에는 bilinear clamp sampler를 준다.
ROCKS_SHADER_PARAMETERS(Name = "LensFlareBlur")
struct alignas(16) LensFlareBlurParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> lensFlareBlurInput;
    GraphTextureParameter<shader::ShaderTexture2D<>> lensFlareBokeh;
};

ROCKS_SHADER_PARAMETERS(Name = "LensFlareBlurRoot", RootConstants)
struct alignas(16) LensFlareBlurConstants {
    // 입력(= 출력) 폭·높이, 사각형 하나로 묶는 칸의 변(texel, 1 이상), 한 줄의 칸 수다.
    shader::ShaderInt4 flareBlurSize;
    // 보케 폭(픽셀), 문턱(r + g + b), 색 배율, 보케 텍스처의 밉이다.
    shader::ShaderFloat4 flareBlurShape;
};

// lens flare 합치기 CS의 자원이다(엔진 타입 LensFlareCompositeCompute): bloom, 흐린 그림(bilinear
// clamp)과 출력(PostBloomFormat)이다.
ROCKS_SHADER_PARAMETERS(Name = "LensFlareComposite")
struct alignas(16) LensFlareCompositeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> lensFlareCompositeBloom;
    GraphTextureParameter<shader::ShaderTexture2D<>> lensFlareCompositeBlur;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        lensFlareCompositeTarget;
};

// 상 여덟 개의 색은 half로 묶어 root 상수 크기(128 byte) 안에 넣는다.
ROCKS_SHADER_PARAMETERS(Name = "LensFlareCompositeRoot", RootConstants)
struct alignas(16) LensFlareCompositeConstants {
    // 출력 폭·높이, bloom이 있으면 1, 0이다.
    shader::ShaderInt4 flareCompositeSize;
    // 모든 상에 곱하는 색 rgb, 0이다.
    shader::ShaderFloat4 flareColor;
    // 상 0–3과 4–7의 크기 배율의 역수다.
    shader::ShaderFloat4 flareInverseScales0;
    shader::ShaderFloat4 flareInverseScales1;
    // 상마다 r(아래 16 bit)과 g(위 16 bit)의 half다.
    shader::ShaderUint4 flareTintsRg0;
    shader::ShaderUint4 flareTintsRg1;
    // b의 half다: 원소 k의 아래가 상 2k, 위가 상 2k + 1이다.
    shader::ShaderUint4 flareTintsB;
};

// 렌즈 왜곡 LUT CS의 출력(RGBA32Float)이다(엔진 타입 LensDistortionLutCompute): xy는 곧은 자리 →
// 왜곡한 자리, zw는 왜곡한 자리 → 곧은 자리의 UV 차이다.
ROCKS_SHADER_PARAMETERS(Name = "LensDistortionLut")
struct alignas(16) LensDistortionLutParameters {
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        lensDistortionLutTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "LensDistortionLutRoot", RootConstants)
struct alignas(16) LensDistortionLutConstants {
    // LUT 폭·높이, 0, 0이다.
    shader::ShaderInt4 distortionLutSize;
    // 반화각의 tan x·y와 그 역수다.
    shader::ShaderFloat4 distortionTangents;
    // Panini 투영 중심의 거리, 세로선을 펴는 세기, 화면 배율과 그 역수다.
    shader::ShaderFloat4 distortionPanini;
};

// 렌즈 왜곡 PS의 자원이다(엔진 타입 LensDistortionPixel): 다 그린 화면(표시 형식)과 왜곡 LUT다.
ROCKS_SHADER_PARAMETERS(Name = "LensDistortion")
struct alignas(16) LensDistortionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> lensDistortionColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> lensDistortionLut;
};

ROCKS_SHADER_PARAMETERS(Name = "LensDistortionRoot", RootConstants)
struct alignas(16) LensDistortionConstants {
    // 화면 사각형의 왼쪽 위 x·y와 폭·높이다(입력과 출력이 같은 좌표다).
    shader::ShaderInt4 distortionRect;
    // LUT 폭·높이, 필터(UpscaleMethod 값), 0이다.
    shader::ShaderInt4 distortionOptions;
    // 화면 밖에서 온 픽셀의 알파, 0, 0, 0이다.
    shader::ShaderFloat4 distortionBorder;
};

// hit proxy 왜곡 CS의 자원이다(엔진 타입 HitProxyDistortCompute).
ROCKS_SHADER_PARAMETERS(Name = "HitProxyDistort")
struct alignas(16) HitProxyDistortParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> hitProxyDistortIds;
    GraphTextureParameter<shader::ShaderTexture2D<float>> hitProxyDistortDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> hitProxyDistortLut;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        hitProxyDistortedIds;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        hitProxyDistortedDepth;
    // 섹션 색(RGBA8Unorm — Renderer 49.10절 SP-RN2d)의 입력과 출력이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> hitProxyDistortSections;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        hitProxyDistortedSections;
};

ROCKS_SHADER_PARAMETERS(Name = "HitProxyDistortRoot", RootConstants)
struct alignas(16) HitProxyDistortConstants {
    // hit proxy 폭·높이와 LUT 폭·높이다.
    shader::ShaderInt4 hitProxyDistortSizes;
};

// 장면 색 옮기기 CS의 자원이다(엔진 타입 LensWarpCompute).
ROCKS_SHADER_PARAMETERS(Name = "LensWarp")
struct alignas(16) LensWarpParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> lensWarpColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> lensWarpLut;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        lensWarpTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "LensWarpRoot", RootConstants)
struct alignas(16) LensWarpConstants {
    // 입력 텍스처 안 사각형의 왼쪽 위 x·y와 폭·높이다.
    shader::ShaderInt4 warpRect;
    // 입력 텍스처의 폭·높이와 LUT 폭·높이다.
    shader::ShaderInt4 warpSizes;
    // x가 0이면 곧은 색을 왜곡한 화면으로, 1이면 왜곡한 색을 곧은 화면으로 옮긴다. 나머지 0이다.
    shader::ShaderInt4 warpOptions;
    // 왜곡한 화면에서 곧은 화면 밖이 보이는 픽셀의 값이다.
    shader::ShaderFloat4 warpOutside;
};

} // namespace rocks::render
