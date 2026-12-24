#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 거친 굴절 pass의 상수와 자원이다(Docs/Design/Renderer 53.10절 FU10). 셰이더 원문은
// /Engine/Private/Distortion/RoughRefraction*다. 빌드가 RoughRefractionShaderParameters.
// shaderparams.h(생성 표)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를
// 만든다. 채우는 쪽은 Renderer/RoughRefractionGpu와 Renderer/DistortionGpu다.
namespace rocks::render {

// 배경 밉 0을 만드는 CS의 자원이다(엔진 타입 RoughRefractionCopyCompute): 장면 색, 장면 깊이,
// 배경(rgb 색, a 거리 m)이다.
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionCopy")
struct alignas(16) RoughRefractionCopyParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> roughRefractionColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> roughRefractionDepth;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        roughRefractionCopyTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionCopyRoot", RootConstants)
struct alignas(16) RoughRefractionCopyConstants {
    shader::ShaderFloat4x4 copyClipToView;
    // 색 텍스처와 깊이 텍스처 안 view 사각형의 왼쪽 위다.
    shader::ShaderInt4 copyRectMins;
    // view 폭·높이, 0, 0이다.
    shader::ShaderInt4 copySize;
    // 색의 상한, 0, 0, 0이다.
    shader::ShaderFloat4 copyLimits;
};

// 배경 밉을 줄이거나 한 축으로 흐리는 CS의 자원이다(엔진 타입 RoughRefractionFilterCompute).
// 입력에는 bilinear clamp sampler를 준다.
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionFilter")
struct alignas(16) RoughRefractionFilterParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> roughRefractionFilterInput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        roughRefractionFilterTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionFilterRoot", RootConstants)
struct alignas(16) RoughRefractionFilterConstants {
    // 출력 폭·높이, 표본 수(1–6), 0이다.
    shader::ShaderInt4 filterSize;
    // 출력 픽셀 중심 → uv 배율 x·y, 표본 하나 간격(입력 texel)의 uv x·y다.
    shader::ShaderFloat4 filterScale;
    // 표본의 (위치, 가중) 여섯이다.
    shader::ShaderFloat4 filterTaps0;
    shader::ShaderFloat4 filterTaps1;
    shader::ShaderFloat4 filterTaps2;
    // 입력 view의 밉 번호(view가 밉 하나를 묶지 못하는 backend만 0이 아니다), 0, 0, 0이다.
    shader::ShaderFloat4 filterInput;
};

// 거친 굴절 적용 PS의 자원이다(엔진 타입 RoughRefractionApplyPixel). 배경에는 trilinear clamp
// sampler를 주고 나머지는 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionApply")
struct alignas(16) RoughRefractionApplyParameters {
    // 누적 offset과 반투명 뒤 장면 색 복사본이다(DistortionApplyParameters와 같다).
    GraphTextureParameter<shader::ShaderTexture2D<>> distortion;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorCopy;
    // 누적한 (분산, coverage)와 가장 가까운 굴절 표면까지의 거리(m)다.
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> refractionVarianceCoverage;
    GraphTextureParameter<shader::ShaderTexture2D<float>> refractionDistance;
    GraphTextureParameter<shader::ShaderTexture2D<>> refractionBackground;
    GraphTextureParameter<shader::ShaderTexture2D<float>> refractionBlueNoise;
};

// 분리 반투명을 위에 합성하는 판이다(엔진 타입 RoughRefractionApplyCompositePixel).
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionApplyComposite")
struct alignas(16) RoughRefractionApplyCompositeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> distortion;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorCopy;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> refractionVarianceCoverage;
    GraphTextureParameter<shader::ShaderTexture2D<float>> refractionDistance;
    GraphTextureParameter<shader::ShaderTexture2D<>> refractionBackground;
    GraphTextureParameter<shader::ShaderTexture2D<float>> refractionBlueNoise;
    // 분리 색(a는 배경 가시도)과 Modulate 투과다(28.4.1절).
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentTransmittance;
};

// 표본별 판이다(엔진 타입 RoughRefractionApplyMsaaPixel). 배경과 파란 잡음은 1표본이다.
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionApplyMsaa")
struct alignas(16) RoughRefractionApplyMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<>> distortion;
    GraphTextureParameter<shader::ShaderTexture2DMS<>> sceneColorCopy;
    GraphTextureParameter<shader::ShaderTexture2DMS<shader::ShaderFloat2>>
        refractionVarianceCoverage;
    GraphTextureParameter<shader::ShaderTexture2DMS<float>> refractionDistance;
    GraphTextureParameter<shader::ShaderTexture2D<>> refractionBackground;
    GraphTextureParameter<shader::ShaderTexture2D<float>> refractionBlueNoise;
};

// 적용 PS 셋이 같이 쓰는 root 상수다.
ROCKS_SHADER_PARAMETERS(Name = "RoughRefractionApplyRoot", RootConstants)
struct alignas(16) RoughRefractionApplyConstants {
    // 읽을 가장 높은 밉, 파란 잡음으로 흔드는 폭, 0, 0이다.
    shader::ShaderFloat4 refractionBlur;
};

} // namespace rocks::render
