#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// convolution bloom pass의 상수와 자원이다(Docs/Design/Renderer 51.8.11절 PP5c). 셰이더 원문은
// /Engine/Private/PostProcess/Bloom/이다. 빌드가 BloomShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/PostConvolutionBloomGpu다.
namespace rocks::render {

// 커널 분석 CS의 자원이다(엔진 타입 BloomKernelReduceCompute): 커널(첫 단)이나 앞 단 결과, 가운데
// texel(BrightestTexel의 결과), 번짐 상한(RingMaximum의 결과)과 출력이다. 단계가 읽지 않는 것은
// 비운다.
ROCKS_SHADER_PARAMETERS(Name = "BloomKernelReduce")
struct alignas(16) BloomKernelReduceParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomReduceSource;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomReduceCenter;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomReduceLimit;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        bloomReduceTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "BloomKernelReduceRoot", RootConstants)
struct alignas(16) BloomKernelReduceConstants {
    // 입력 폭·높이와 출력 폭·높이다.
    shader::ShaderInt4 reduceSizes;
    // 가운데 둘레를 볼 때: 첫 texel의 offset x·y(음수), 음수 좌표를 없애려고 더하는 커널 크기의
    // 배수 x·y다.
    shader::ShaderInt4 reduceWindow;
    // view 픽셀 하나의 지름(커널 texel), 0, 0, 0이다.
    shader::ShaderFloat4 reduceShape;
};

// 커널을 자르고 줄이는 CS의 자원이다(엔진 타입 BloomKernelFilterCompute): 입력(줄일 때 bilinear
// clamp sampler), 번짐 상한과 출력이다.
ROCKS_SHADER_PARAMETERS(Name = "BloomKernelFilter")
struct alignas(16) BloomKernelFilterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomFilterSource;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomFilterLimit;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        bloomFilterTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "BloomKernelFilterRoot", RootConstants)
struct alignas(16) BloomKernelFilterConstants {
    // 입력 폭·높이와 출력 폭·높이다.
    shader::ShaderInt4 filterSizes;
};

// 커널을 주기가 주파수 크기인 그림으로 옮기는 CS의 자원이다(엔진 타입 BloomKernelResizeCompute).
// 입력에는 bilinear wrap sampler를 준다.
ROCKS_SHADER_PARAMETERS(Name = "BloomKernelResize")
struct alignas(16) BloomKernelResizeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomResizeSource;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomResizeCenter;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        bloomResizeTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "BloomKernelResizeRoot", RootConstants)
struct alignas(16) BloomKernelResizeConstants {
    // 출력 폭·높이(주파수 크기)와 줄이기 전 커널의 폭·높이다.
    shader::ShaderInt4 resizeSizes;
    // 출력에서 커널 한 변의 픽셀 수, 0, 0, 0이다.
    shader::ShaderFloat4 resizeShape;
};

// 장면과 bloom에 곱할 배율 CS의 자원이다(엔진 타입 BloomConvolutionApplyCompute): 커널 가운데
// 에너지, 번짐 에너지(1 × 1)와 출력 2 × 1(장면 배율, bloom 배율)이다.
ROCKS_SHADER_PARAMETERS(Name = "BloomConvolutionApply")
struct alignas(16) BloomConvolutionApplyParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomApplyCenter;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomApplyScatter;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        bloomApplyTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "BloomConvolutionApplyRoot", RootConstants)
struct alignas(16) BloomConvolutionApplyConstants {
    // 번짐 세기(scatterDispersion × bloomIntensity × intensity), 0, 0, 0이다.
    shader::ShaderFloat4 applyIntensity;
};

// FFT CS의 자원이다(엔진 타입 BloomFftCompute). source는 그림이나 스펙트럼, factor는 합성곱이면
// 커널 스펙트럼, 실수 역변환이면 배율(BloomConvolutionApply 결과)이다. 실수 역변환만 colorTarget에
// 쓰고 나머지는 spectrumTarget에 쓴다. 단계가 쓰지 않는 것은 비운다.
ROCKS_SHADER_PARAMETERS(Name = "BloomFft")
struct alignas(16) BloomFftParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomFftSource;
    GraphTextureParameter<shader::ShaderTexture2D<>> bloomFftFactor;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        bloomFftSpectrumTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        bloomFftColorTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "BloomFftRoot", RootConstants)
struct alignas(16) BloomFftConstants {
    // 변환 길이 N(2의 거듭제곱), log2 N, 읽는 표본 수(나머지는 0), 쓰는 표본 수다.
    shader::ShaderInt4 fftLength;
    // 그림의 왼쪽 위 texel x·y, 그림의 y축을 변환하는가(0·1), 첫 축 길이 ÷ 2다.
    shader::ShaderInt4 fftPlace;
    // pre-filter의 min·max·배율, 켬(0·1)이다.
    shader::ShaderFloat4 fftPreFilter;
};

} // namespace rocks::render
