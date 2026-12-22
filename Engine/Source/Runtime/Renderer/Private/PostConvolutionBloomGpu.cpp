#include <Renderer/PostConvolutionBloomGpu.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/PostChainGpu.h>
#include <RendererShaders/BloomShaderParameters.h>
#include <RendererShaders/BloomShaderParameters.shaderparams.h>

// convolution bloom pass(Docs/Design/Renderer 51.8.11절 PP5c)다.
namespace rocks::render {

namespace {

using post_pass::BilinearSampler;
using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;
using post_pass::OpenPasses;

TraceScopeName KernelReducePassName("Renderer.BloomKernelReduce");
TraceScopeName KernelFilterPassName("Renderer.BloomKernelFilter");
TraceScopeName KernelResizePassName("Renderer.BloomKernelResize");
TraceScopeName ConvolutionApplyPassName("Renderer.BloomConvolutionApply");
TraceScopeName KernelFftPassName("Renderer.BloomKernelFft");
TraceScopeName SceneFftPassName("Renderer.BloomSceneFft");

// 공유 메모리 FFT가 긴 줄(4096)을 담는 데 필요한 byte다.
constexpr uint32 LongLineBytes = static_cast<uint32>(BloomFftLongLength) * 2 * sizeof(float);

graphics::PipelineBindingNames KernelReduceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "bloomReduceTarget";
    return names;
}

graphics::PipelineBindingNames KernelFilterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "bloomFilterTarget";
    return names;
}

graphics::PipelineBindingNames ResizeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "bloomResizeTarget";
    return names;
}

graphics::PipelineBindingNames ApplyBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "bloomApplyTarget";
    return names;
}

graphics::PipelineBindingNames FftBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "bloomFftSpectrumTarget";
    names.writableTextures[1] = "bloomFftColorTarget";
    return names;
}

// pass를 넣을 때 늘 같이 다니는 것이다.
struct PassContext {
    RenderGraph& graph;
    PipelineCache& cache;
    ShaderSet& shaders;
    const ConvolutionBloomShaders& opened;
};

// 커널 분석 하나의 입력이다. window가 참이면 커널 전체가 아니라 가운데 둘레를 본다.
struct ReduceStep {
    BloomKernelReduceStep first;
    BloomKernelReduceStep rest;
    GraphTexture center{};
    GraphTexture limit{};
    bool window = false;
    const char* name = "";
};

// kernel을 1 × 1까지 줄인다.
Result<GraphTexture> AddReduce(const PassContext& context, const PostLensTexture& kernel,
                               const BloomKernelSurvey& survey, const ReduceStep& step) noexcept {
    using ResultType = Result<GraphTexture>;
    GraphTexture source = kernel.texture;
    IntVec2 size = kernel.size;
    IntVec2 reduced((size.x + BloomReduceSide - 1) / BloomReduceSide,
                    (size.y + BloomReduceSide - 1) / BloomReduceSide);
    if (step.window) {
        reduced = IntVec2(survey.windowTiles, survey.windowTiles);
    }

    BloomKernelReduceStep kind = step.first;
    for (;;) {
        auto target = CreateTarget(context.graph, true, reduced, BloomSpectrumFormat, step.name);
        auto* parameters = context.graph.AllocateParameters<BloomKernelReduceParameters>();
        if (!target || parameters == nullptr) {
            return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
        }

        parameters->bloomReduceSource.texture = source;
        parameters->bloomReduceTarget.view = target.Value().write;
        if (kind == step.first) {
            parameters->bloomReduceCenter.texture = step.center;
            parameters->bloomReduceLimit.texture = step.limit;
        }

        const int32 half = survey.windowTiles * BloomReduceSide / 2;
        BloomKernelReduceConstants constants{};
        constants.reduceSizes = {size.x, size.y, reduced.x, reduced.y};
        constants.reduceWindow = {-half, -half, survey.wrap.x, survey.wrap.y};
        constants.reduceShape = {survey.diameter, 0.0f, 0.0f, 0.0f};
        const PostShaderPass& pass = context.opened.kernelReduce[static_cast<uint32>(kind)];
        if (auto added = AddComputeParametersPass(context.graph, context.cache, context.shaders,
                                                  pass.entry, *pass.map, KernelReduceBindingNames(),
                                                  parameters, &constants, GroupsOf(reduced),
                                                  KernelReducePassName, "bloom kernel reduce");
            !added) {
            return ResultType::Failure(added.Error());
        }

        source = target.Value().texture;
        if (reduced.x == 1 && reduced.y == 1) {
            return ResultType::Success(source);
        }

        size = reduced;
        reduced = IntVec2((size.x + BloomReduceSide - 1) / BloomReduceSide,
                          (size.y + BloomReduceSide - 1) / BloomReduceSide);
        kind = step.rest;
    }
}

// 커널을 번짐 상한으로 자르거나(limit이 있으면) 반으로 줄인다.
Result<GraphTexture> AddFilter(const PassContext& context, GraphTexture source, IntVec2 inputSize,
                               IntVec2 outputSize, GraphTexture limit) noexcept {
    using ResultType = Result<GraphTexture>;
    const bool downsample = limit.IsNull();
    auto target = CreateTarget(context.graph, true, outputSize, PostBloomFormat,
                               downsample ? "BloomKernelHalf" : "BloomKernelClamped");
    auto* parameters = context.graph.AllocateParameters<BloomKernelFilterParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->bloomFilterSource.texture = source;
    if (downsample) {
        parameters->bloomFilterSource.sampler = BilinearSampler(graphics::AddressMode::Clamp);
    } else {
        parameters->bloomFilterLimit.texture = limit;
    }

    parameters->bloomFilterTarget.view = target.Value().write;
    BloomKernelFilterConstants constants{};
    constants.filterSizes = {inputSize.x, inputSize.y, outputSize.x, outputSize.y};
    const PostShaderPass& pass = context.opened.kernelFilter[downsample ? 1 : 0];
    if (auto added = AddComputeParametersPass(context.graph, context.cache, context.shaders,
                                              pass.entry, *pass.map, KernelFilterBindingNames(),
                                              parameters, &constants, GroupsOf(outputSize),
                                              KernelFilterPassName, "bloom kernel filter");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

// FFT 한 단계다. lines는 변환할 줄 수(group 수)다.
struct FftStep {
    BloomFftStage stage = BloomFftStage::ForwardReal;
    int32 length = 0;
    int32 readCount = 0;
    int32 writeCount = 0;
    int32 lines = 0;
    // 그림을 읽거나 쓰는 단계의 그림 자리와 방향이다.
    IntVec2 imageMin{};
    bool vertical = false;
    int32 firstHalf = 0;
    // null이 아니면 pre-filter를 건다.
    const PostConvolutionBloomSettings* preFilter = nullptr;
    GraphTexture source{};
    GraphTexture factor{};
    GraphTextureView spectrumTarget{};
    GraphTextureView colorTarget{};
    TraceScopeName* name = nullptr;
};

Result<void> AddFft(const PassContext& context, const FftStep& step) noexcept {
    auto* parameters = context.graph.AllocateParameters<BloomFftParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->bloomFftSource.texture = step.source;
    parameters->bloomFftFactor.texture = step.factor;
    parameters->bloomFftSpectrumTarget.view = step.spectrumTarget;
    parameters->bloomFftColorTarget.view = step.colorTarget;
    int32 logLength = 0;
    while ((1 << logLength) < step.length) {
        ++logLength;
    }

    BloomFftConstants constants{};
    constants.fftLength = {step.length, logLength, step.readCount, step.writeCount};
    constants.fftPlace = {step.imageMin.x, step.imageMin.y, step.vertical ? 1 : 0, step.firstHalf};
    if (step.preFilter != nullptr) {
        constants.fftPreFilter = {step.preFilter->preFilterMin, step.preFilter->preFilterMax,
                                  step.preFilter->preFilterMultiplier, 1.0f};
    }

    const PostShaderPass& pass =
        context.opened.fft[BloomFftPermutation(step.stage, step.length > BloomFftShortLength)];
    const ComputeGroupCount groups{static_cast<uint32>(step.lines), 1, 1};
    return AddComputeParametersPass(context.graph, context.cache, context.shaders, pass.entry,
                                    *pass.map, FftBindingNames(), parameters, &constants, groups,
                                    *step.name, "bloom FFT");
}

} // namespace

int32 ConvolutionBloomMaxLength(const graphics::DeviceCaps& caps) noexcept {
    return caps.limits.computeSharedMemoryBytes >= LongLineBytes ? BloomFftLongLength
                                                                 : BloomFftShortLength;
}

Result<void> OpenConvolutionBloom(Allocator& allocator, ShaderSet& shaders,
                                  ConvolutionBloomShaders& out) noexcept {
    ConvolutionBloomShaders opened;
    if (auto passes = OpenPasses(allocator, shaders, BloomKernelReduceComputeType,
                                 shader::ShaderParameterLayoutOf<BloomKernelReduceParameters>(),
                                 KernelReduceBindingNames(), opened.kernelReduce);
        !passes) {
        return passes;
    }

    if (auto passes = OpenPasses(allocator, shaders, BloomKernelFilterComputeType,
                                 shader::ShaderParameterLayoutOf<BloomKernelFilterParameters>(),
                                 KernelFilterBindingNames(), opened.kernelFilter);
        !passes) {
        return passes;
    }

    if (auto passes = OpenPasses(allocator, shaders, BloomFftComputeType,
                                 shader::ShaderParameterLayoutOf<BloomFftParameters>(),
                                 FftBindingNames(), opened.fft);
        !passes) {
        return passes;
    }

    auto apply = OpenPass(allocator, shaders, BloomConvolutionApplyComputeType, 0,
                          shader::ShaderParameterLayoutOf<BloomConvolutionApplyParameters>(),
                          ApplyBindingNames());
    if (!apply) {
        return Result<void>::Failure(apply.Error());
    }

    auto resize = OpenPass(allocator, shaders, BloomKernelResizeComputeType, 0,
                           shader::ShaderParameterLayoutOf<BloomKernelResizeParameters>(),
                           ResizeBindingNames());
    if (!resize) {
        return Result<void>::Failure(resize.Error());
    }

    opened.apply = Move(apply.Value());
    opened.kernelResize = Move(resize.Value());
    out = Move(opened);
    return Result<void>::Success();
}

Result<PostLensTexture> AddBuiltinBloomKernel(RenderGraph& graph) noexcept {
    using ResultType = Result<PostLensTexture>;
    auto pixels = graph.Arena().TryNewArray<uint16>(BuiltinBloomKernelValues);
    if (!pixels) {
        return ResultType::Failure(pixels.Error());
    }

    (void)MakeBuiltinBloomKernel(pixels.Value());
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(BuiltinBloomKernelSize);
    desc.height = static_cast<uint32>(BuiltinBloomKernelSize);
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "BuiltinBloomKernel");
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(pixels.Value().Data()),
                                  BuiltinBloomKernelValues * sizeof(uint16));
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, bytes); !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    PostLensTexture result;
    result.texture = texture.Value();
    result.size = IntVec2(BuiltinBloomKernelSize, BuiltinBloomKernelSize);
    return ResultType::Success(result);
}

Result<BloomKernelTextures> AddBloomKernelPasses(RenderGraph& graph, PipelineCache& cache,
                                                 ShaderSet& shaders,
                                                 const ConvolutionBloomShaders& opened,
                                                 const ConvolutionBloomPlan& plan,
                                                 const PostLensTexture& kernel) noexcept {
    using ResultType = Result<BloomKernelTextures>;
    if (!opened.IsOpen() || !kernel.Present()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const PassContext context{graph, cache, shaders, opened};
    const BloomKernelSurvey survey = SurveyBloomKernel(kernel.size, plan.kernelPixels);
    auto center = AddReduce(context, kernel, survey,
                            {.first = BloomKernelReduceStep::BrightestTexel,
                             .rest = BloomKernelReduceStep::BrightestReduce,
                             .name = "BloomKernelCenter"});
    if (!center) {
        return ResultType::Failure(center.Error());
    }

    auto limit = AddReduce(context, kernel, survey,
                           {.first = BloomKernelReduceStep::RingMaximum,
                            .rest = BloomKernelReduceStep::MaximumReduce,
                            .center = center.Value(),
                            .window = true,
                            .name = "BloomKernelLimit"});
    if (!limit) {
        return ResultType::Failure(limit.Error());
    }

    auto centerEnergy = AddReduce(context, kernel, survey,
                                  {.first = BloomKernelReduceStep::CenterEnergy,
                                   .rest = BloomKernelReduceStep::SumReduce,
                                   .center = center.Value(),
                                   .limit = limit.Value(),
                                   .window = true,
                                   .name = "BloomKernelCenterEnergy"});
    if (!centerEnergy) {
        return ResultType::Failure(centerEnergy.Error());
    }

    auto scatterEnergy = AddReduce(context, kernel, survey,
                                   {.first = BloomKernelReduceStep::ScatterEnergy,
                                    .rest = BloomKernelReduceStep::SumReduce,
                                    .limit = limit.Value(),
                                    .name = "BloomKernelScatterEnergy"});
    if (!scatterEnergy) {
        return ResultType::Failure(scatterEnergy.Error());
    }

    auto filtered = AddFilter(context, kernel.texture, kernel.size, kernel.size, limit.Value());
    if (!filtered) {
        return ResultType::Failure(filtered.Error());
    }

    GraphTexture shape = filtered.Value();
    IntVec2 size = kernel.size;
    for (uint32 step = 0; step < survey.halvings; ++step) {
        const IntVec2 half(size.x / 2, size.y / 2);
        auto smaller = AddFilter(context, shape, size, half, GraphTexture{});
        if (!smaller) {
            return ResultType::Failure(smaller.Error());
        }

        shape = smaller.Value();
        size = half;
    }

    auto resized =
        CreateTarget(graph, true, plan.frequencySize, BloomSpectrumFormat, "BloomKernelResized");
    auto* parameters = graph.AllocateParameters<BloomKernelResizeParameters>();
    if (!resized || parameters == nullptr) {
        return ResultType::Failure(!resized ? resized.Error() : ErrorCode::OutOfMemory);
    }

    parameters->bloomResizeSource.texture = shape;
    parameters->bloomResizeSource.sampler = BilinearSampler(graphics::AddressMode::Wrap);
    parameters->bloomResizeCenter.texture = center.Value();
    parameters->bloomResizeTarget.view = resized.Value().write;
    BloomKernelResizeConstants constants{};
    constants.resizeSizes = {plan.frequencySize.x, plan.frequencySize.y, kernel.size.x,
                             kernel.size.y};
    constants.resizeShape = {plan.kernelPixels, 0.0f, 0.0f, 0.0f};
    if (auto added = AddComputeParametersPass(graph, cache, shaders, opened.kernelResize.entry,
                                              *opened.kernelResize.map, ResizeBindingNames(),
                                              parameters, &constants, GroupsOf(plan.frequencySize),
                                              KernelResizePassName, "bloom kernel resize");
        !added) {
        return ResultType::Failure(added.Error());
    }

    const IntVec2 spectrumSize(plan.FirstLength() + 2, plan.SecondLength());
    auto rows = CreateTarget(graph, true, spectrumSize, BloomSpectrumFormat, "BloomKernelRows");
    auto spectrum =
        CreateTarget(graph, true, spectrumSize, BloomSpectrumFormat, "BloomKernelSpectrum");
    if (!rows || !spectrum) {
        return ResultType::Failure(!rows ? rows.Error() : spectrum.Error());
    }

    if (auto added = AddFft(context, {.stage = BloomFftStage::ForwardReal,
                                      .length = plan.FirstLength(),
                                      .readCount = plan.FirstLength(),
                                      .lines = plan.SecondLength(),
                                      .vertical = plan.verticalFirst,
                                      .source = resized.Value().texture,
                                      .spectrumTarget = rows.Value().write,
                                      .name = &KernelFftPassName});
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (auto added = AddFft(context, {.stage = BloomFftStage::ForwardComplex,
                                      .length = plan.SecondLength(),
                                      .readCount = plan.SecondLength(),
                                      .writeCount = plan.SecondLength(),
                                      .lines = spectrumSize.x,
                                      .source = rows.Value().texture,
                                      .spectrumTarget = spectrum.Value().write,
                                      .name = &KernelFftPassName});
        !added) {
        return ResultType::Failure(added.Error());
    }

    BloomKernelTextures result;
    result.spectrum = spectrum.Value().texture;
    result.centerEnergy = centerEnergy.Value();
    result.scatterEnergy = scatterEnergy.Value();
    return ResultType::Success(result);
}

Result<ConvolutionBloomResult>
AddConvolutionBloomPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const ConvolutionBloomShaders& opened, const ConvolutionBloomPlan& plan,
                          const PostSettings& settings, const BloomKernelTextures& kernel,
                          const ConvolutionBloomSource& source) noexcept {
    using ResultType = Result<ConvolutionBloomResult>;
    if (!opened.IsOpen() || !kernel.Present() || source.texture.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const PassContext context{graph, cache, shaders, opened};
    auto apply =
        CreateTarget(graph, true, IntVec2(2, 1), BloomSpectrumFormat, "BloomConvolutionApply");
    auto* applyParameters = graph.AllocateParameters<BloomConvolutionApplyParameters>();
    if (!apply || applyParameters == nullptr) {
        return ResultType::Failure(!apply ? apply.Error() : ErrorCode::OutOfMemory);
    }

    applyParameters->bloomApplyCenter.texture = kernel.centerEnergy;
    applyParameters->bloomApplyScatter.texture = kernel.scatterEnergy;
    applyParameters->bloomApplyTarget.view = apply.Value().write;
    BloomConvolutionApplyConstants applyConstants{};
    applyConstants.applyIntensity = {ConvolutionBloomIntensity(settings), 0.0f, 0.0f, 0.0f};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.apply.entry, *opened.apply.map, ApplyBindingNames(),
            applyParameters, &applyConstants, ComputeGroupCount{1, 1, 1}, ConvolutionApplyPassName,
            "bloom convolution apply");
        !added) {
        return ResultType::Failure(added.Error());
    }

    // 그림이 있는 줄만 변환하고 쓴다.
    const IntVec2 spectrumSize(plan.FirstLength() + 2, plan.SecondImage());
    auto rows = CreateTarget(graph, true, spectrumSize, BloomSpectrumFormat, "BloomSceneRows");
    auto convolved =
        CreateTarget(graph, true, spectrumSize, BloomSpectrumFormat, "BloomSceneConvolved");
    auto bloom = CreateTarget(graph, true, plan.imageSize, PostBloomFormat, "BloomConvolution");
    if (!rows || !convolved || !bloom) {
        return ResultType::Failure(!rows        ? rows.Error()
                                   : !convolved ? convolved.Error()
                                                : bloom.Error());
    }

    if (auto added = AddFft(context, {.stage = BloomFftStage::ForwardReal,
                                      .length = plan.FirstLength(),
                                      .readCount = plan.FirstImage(),
                                      .lines = plan.SecondImage(),
                                      .imageMin = source.rectMin,
                                      .vertical = plan.verticalFirst,
                                      .preFilter = &settings.convolutionBloom,
                                      .source = source.texture,
                                      .spectrumTarget = rows.Value().write,
                                      .name = &SceneFftPassName});
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (auto added = AddFft(context, {.stage = BloomFftStage::Convolve,
                                      .length = plan.SecondLength(),
                                      .readCount = plan.SecondImage(),
                                      .writeCount = plan.SecondImage(),
                                      .lines = spectrumSize.x,
                                      .firstHalf = plan.FirstLength() / 2,
                                      .source = rows.Value().texture,
                                      .factor = kernel.spectrum,
                                      .spectrumTarget = convolved.Value().write,
                                      .name = &SceneFftPassName});
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (auto added = AddFft(context, {.stage = BloomFftStage::InverseReal,
                                      .length = plan.FirstLength(),
                                      .readCount = plan.FirstLength(),
                                      .writeCount = plan.FirstImage(),
                                      .lines = plan.SecondImage(),
                                      .vertical = plan.verticalFirst,
                                      .source = convolved.Value().texture,
                                      .factor = apply.Value().texture,
                                      .colorTarget = bloom.Value().write,
                                      .name = &SceneFftPassName});
        !added) {
        return ResultType::Failure(added.Error());
    }

    ConvolutionBloomResult result;
    result.bloom = bloom.Value().texture;
    result.apply = apply.Value().texture;
    return ResultType::Success(result);
}

} // namespace rocks::render
