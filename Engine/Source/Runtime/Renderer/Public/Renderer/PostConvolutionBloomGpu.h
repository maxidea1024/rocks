#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/PostLensGpu.h>
#include <Renderer/PostShaderPass.h>
#include <RendererShaders/BloomShaderTypes.h>

// convolution bloom의 그래프 쪽이다(Docs/Design/Renderer 51.8.11절 PP5c). 커널 준비(가운데·에너지
// 분석 → 자르기 → 옮기기 → FFT)와 장면 합성곱을 나눠 준비 결과를 프레임 사이에 다시 쓴다.
//
// 사용 예(렌더러가 view마다):
//   render::PostConvolutionBloomInputs bloom;
//   bloom.shaders = &opened;           // OpenConvolutionBloom
//   bloom.shaderSet = &set;
//   bloom.plan = plan;                 // PlanConvolutionBloom
//   bloom.kernel = kernelTexture;      // 없으면 내장 커널
//   bloom.prepared = cachedKernel;     // 없으면 사슬이 만들어 PostChainOutputs::bloomKernel로 준다
//   chainInputs.convolutionBloom = &bloom;
namespace rocks::render {

struct PostSettings;

// 스펙트럼과 에너지 텍스처의 형식이다.
inline constexpr graphics::PixelFormat BloomSpectrumFormat = graphics::PixelFormat::RGBA32Float;

// 열린 convolution bloom 셰이더다.
struct ConvolutionBloomShaders {
    PostShaderPass kernelReduce[BloomKernelReduceStepCount];
    // 0은 자르기, 1은 반으로 줄이기다.
    PostShaderPass kernelFilter[2];
    PostShaderPass kernelResize;
    PostShaderPass apply;
    PostShaderPass fft[BloomFftPermutationCount];

    bool IsOpen() const noexcept {
        return kernelResize.map != nullptr;
    }
};

// 준비한 커널이다. spectrum은 (첫 축 길이 + 2) × 둘째 축 길이이고 에너지는 1 × 1이다.
struct BloomKernelTextures {
    GraphTexture spectrum;
    GraphTexture centerEnergy;
    GraphTexture scatterEnergy;

    bool Present() const noexcept {
        return !spectrum.IsNull() && !centerEnergy.IsNull() && !scatterEnergy.IsNull();
    }
};

// 사슬이 받는 입력이다.
struct PostConvolutionBloomInputs {
    // OpenConvolutionBloom이 연 셰이더와 그 셰이더 집합이다.
    const ConvolutionBloomShaders* shaders = nullptr;
    ShaderSet* shaderSet = nullptr;
    ConvolutionBloomPlan plan;
    PostLensTexture kernel;
    // 같은 BloomKernelKey로 전에 준비한 커널이다. 없으면 kernel로 새로 준비한다.
    BloomKernelTextures prepared;
};

// 장치가 한 번에 변환하는 가장 긴 줄이다(compute 공유 메모리가 32 KB면 4096, 작으면 2048).
ROCKS_RENDERER_API int32 ConvolutionBloomMaxLength(const graphics::DeviceCaps& caps) noexcept;

// 셰이더 집합에서 convolution bloom 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenConvolutionBloom(Allocator& allocator, ShaderSet& shaders,
                                                     ConvolutionBloomShaders& out) noexcept;

// 내장 커널(MakeBuiltinBloomKernel)을 그래프에 올린다.
ROCKS_RENDERER_API Result<PostLensTexture> AddBuiltinBloomKernel(RenderGraph& graph) noexcept;

// 커널을 준비하는 pass들을 넣는다. 오류: 열리지 않은 셰이더나 빈 텍스처는 InvalidArgument, 그 밖은
// 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<BloomKernelTextures>
AddBloomKernelPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                     const ConvolutionBloomShaders& opened, const ConvolutionBloomPlan& plan,
                     const PostLensTexture& kernel) noexcept;

// 합성곱할 장면 색이다. rectMin부터 plan.imageSize 픽셀을 읽는다.
struct ConvolutionBloomSource {
    GraphTexture texture;
    IntVec2 rectMin;
};

struct ConvolutionBloomResult {
    // bloom(plan.imageSize, RGBA16Float, 원점 사각형, 알파 0)이다.
    GraphTexture bloom;
    // 2 × 1 텍스처다: texel 0의 rgb는 tone map이 장면 색에 곱할 배율, 1은 bloom에 이미 곱한
    // 배율이다.
    GraphTexture apply;
};

// 장면 색을 커널과 합성곱하는 pass들을 넣는다.
ROCKS_RENDERER_API Result<ConvolutionBloomResult>
AddConvolutionBloomPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const ConvolutionBloomShaders& opened, const ConvolutionBloomPlan& plan,
                          const PostSettings& settings, const BloomKernelTextures& kernel,
                          const ConvolutionBloomSource& source) noexcept;

} // namespace rocks::render
