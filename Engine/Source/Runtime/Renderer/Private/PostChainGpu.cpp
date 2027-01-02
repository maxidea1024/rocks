#include <Renderer/PostChainGpu.h>

#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/ExposureIlluminance.h>
#include <Renderer/MiniFont.h>
#include <Renderer/LayeredVisualizeLabels.h>
#include <Renderer/PolyteVisualizeLabels.h>
#include <Renderer/VirtualShadowVisualizeLabels.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostExposureReadback.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostLensFlareGpu.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/PostUpscale.h>
#include <Renderer/PostVisualizeLocalExposure.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/PostVisualizeHdr.h>
#include <Renderer/PostVisualizeSuperResolution.h>
#include <Renderer/Upscaler.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// 후처리 사슬(TAA·histogram·노출·bloom·CombineLUT·tone map·FXAA·spatial
// upscale)이다(Docs/Design/Renderer 29장 RS6a–d).
namespace rocks::render {

namespace {

// 노출 휘도 가중 상수(xyz, w 0)다(51.4.6절 PP1f2 — UE EyeAdaptation_LuminanceWeights).
shader::ShaderFloat4 ExposureWeightsConstant(const EyeAdaptationParameters& parameters) noexcept {
    return {static_cast<float>(parameters.luminanceWeights[0]),
            static_cast<float>(parameters.luminanceWeights[1]),
            static_cast<float>(parameters.luminanceWeights[2]), 0.0f};
}

using post_pass::AddEmptyTexture;
using post_pass::WithColorFormat;

TraceScopeName PostHistogramPassName("Renderer.PostHistogram");
TraceScopeName EyeAdaptationPassName("Renderer.EyeAdaptation");
TraceScopeName BasicEyeAdaptationPassName("Renderer.BasicEyeAdaptation");
TraceScopeName PostExposureReadbackPassName("Renderer.PostExposureReadback");
TraceScopeName LocalExposureGridPassName("Renderer.LocalExposureGrid");
TraceScopeName LocalExposureLogLuminancePassName("Renderer.LocalExposureLogLuminance");
TraceScopeName LocalExposureBlurPassName("Renderer.LocalExposureBlur");
TraceScopeName LocalExposureFusionSetupPassName("Renderer.LocalExposureFusionSetup");
TraceScopeName LocalExposureFusionDownsamplePassName("Renderer.LocalExposureFusionDownsample");
TraceScopeName LocalExposureFusionBlendPassName("Renderer.LocalExposureFusionBlend");
TraceScopeName PostTonemapPassName("Renderer.PostTonemap");
TraceScopeName BloomDownsamplePassName("Renderer.BloomDownsample");
TraceScopeName PostHalfResPassName("Renderer.PostHalfResSceneColor");
TraceScopeName PostQuarterResPassName("Renderer.PostQuarterResSceneColor");
TraceScopeName PostEighthResPassName("Renderer.PostEighthResSceneColor");
TraceScopeName SceneDownsamplePassName("Renderer.SceneDownsample");
TraceScopeName BloomSetupPassName("Renderer.BloomSetup");
TraceScopeName BloomBlurPassName("Renderer.BloomBlur");
TraceScopeName PostFxaaPassName("Renderer.PostFxaa");
TraceScopeName PostCanvasTextPassName("Renderer.PostCanvasText");
TraceScopeName VisualizeLocalExposurePassName("Renderer.VisualizeLocalExposure");
TraceScopeName VisualizeBufferPassName("Renderer.VisualizeBuffer");
TraceScopeName VisualizeHdrPassName("Renderer.VisualizeHdr");
TraceScopeName PostHistogramReducePassName("Renderer.PostHistogramReduce");
TraceScopeName PostTranslucencyComposePassName("Renderer.PostTranslucencyCompose");
// UE SharpenDiv6(sharpen ÷ 6)다.
constexpr float PostSharpenDivisor = 6.0f;

// compute 하나의 dispatch 기록이다(pass 람다가 값으로 잡는다). 읽기 텍스처는 slot 넷까지다.
// target2는 쓰기 slot 1(null이면 묶지 않는다 — 노출 CS의 평균 지역 노출), localExposure는 상수 블록
// LocalExposure(blockSlot에 SetConstantData — 51.4.3절 PP1c1, hasBlock일 때만)다.
template <class Constants>
struct PostComputeDispatch {
    graphics::PipelineHandle pipeline;
    uint32 readSlots[4] = {0, 0, 0, 0};
    GraphTexture reads[4]{};
    uint32 readCount = 0;
    GraphTextureView target;
    GraphTextureView target2;
    Constants constants;
    bool hasBlock = false;
    uint32 blockSlot = 0;
    LocalExposureConstants localExposure{};
    ComputeGroupCount groups;
    const char* what = "";
};

template <class Constants>
void ExecutePostCompute(GraphPassContext& pass,
                        const PostComputeDispatch<Constants>& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        commands.SetTexture(graphics::ShaderStage::Compute, dispatch.readSlots[index],
                            pass.Texture(dispatch.reads[index]));
    }

    commands.SetWritableTexture(0, pass.View(dispatch.target));
    if (!dispatch.target2.IsNull()) {
        commands.SetWritableTexture(1, pass.View(dispatch.target2));
    }

    if (dispatch.hasBlock &&
        !commands.SetConstantData(
            graphics::ShaderStage::Compute, dispatch.blockSlot,
            Span<const uint8>(reinterpret_cast<const uint8*>(&dispatch.localExposure),
                              sizeof(dispatch.localExposure)))) {
        Log::Error(LogRenderer,
                   "Renderer post {Pass} local exposure constants could not be set; the pass is "
                   "skipped",
                   dispatch.what);
        return;
    }

    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.constants))) {
        Log::Error(LogRenderer,
                   "Renderer post {Pass} constants could not be set; the pass is skipped",
                   dispatch.what);
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

Result<GraphTexture> CreatePostTexture(RenderGraph& graph, graphics::TextureDimension dimension,
                                       uint32 width, uint32 height, uint32 depth,
                                       graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = width;
    desc.height = height;
    desc.depth = depth;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

Result<GraphTextureView> WriteView(RenderGraph& graph, GraphTexture texture) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, desc);
}

Result<uint32> FindSlot(ShaderSet& shaders, uint32 entry, const char* name,
                        const char* type) noexcept {
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry);
    auto slot = layout != nullptr ? graphics::FindTextureSlot(*layout, name)
                                  : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer post shader {Type} has no texture {Name}: {Error}", type,
                   name, ErrorCodeName(slot.Error()));
    }

    return slot;
}

Result<uint32> FindPixelEntry(ShaderSet& shaders, uint64 type, const char* name) noexcept {
    auto entry = shaders.FindEntry(type, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   name, ErrorCodeName(entry.Error()));
    }

    return entry;
}

// 상수 블록 slot을 찾는다(51.4.3절 PP1c1 — 지역 노출 LocalExposure).
Result<uint32> FindBlock(ShaderSet& shaders, uint32 entry, const char* name,
                         const char* type) noexcept {
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry);
    auto slot = layout != nullptr ? graphics::FindConstantBufferSlot(*layout, name)
                                  : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer post shader {Type} has no constant block {Name}: {Error}",
                   type, name, ErrorCodeName(slot.Error()));
    }

    return slot;
}

// target2는 쓰기 slot 1 이름이다(null이면 slot 0만).
Result<graphics::PipelineHandle> OpenCompute(ShaderSet& shaders, PipelineCache& cache,
                                             shader::ShaderTypeName type, const char* target,
                                             uint32 constantBytes, uint32& entryOut,
                                             const char* target2 = nullptr,
                                             uint32 permutation = 0) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   type.name, ErrorCodeName(entry.Error()));
        return Result<graphics::PipelineHandle>::Failure(entry.Error());
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = constantBytes;
    request.state.bindings.writableTextures[0] = target;
    if (target2 != nullptr) {
        request.state.bindings.writableTextures[1] = target2;
    }

    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer post {Type} pipeline could not be created: {Error}",
                   type.name, ErrorCodeName(pipeline.Error()));
        return pipeline;
    }

    entryOut = entry.Value();
    return pipeline;
}

// 2D 단 텍스처와 쓰기 view를 만든다.
Result<GraphTextureView> CreateBloomTexture(RenderGraph& graph, IntVec2 size, const char* name,
                                            GraphTexture& texture) noexcept {
    auto created =
        CreatePostTexture(graph, graphics::TextureDimension::Texture2D, static_cast<uint32>(size.x),
                          static_cast<uint32>(size.y), 1, PostBloomFormat, name);
    if (!created) {
        return Result<GraphTextureView>::Failure(created.Error());
    }

    texture = created.Value();
    return WriteView(graph, texture);
}

template <class Constants>
Result<void> AddBloomCompute(RenderGraph& graph, TraceScopeName& name,
                             const PostComputeDispatch<Constants>& dispatch) noexcept {
    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        accesses.Texture(dispatch.reads[index], graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [dispatch](GraphPassContext& pass) noexcept { ExecutePostCompute(pass, dispatch); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 지역 노출 읽기 자리 둘이다(51.4.3절 PP1c2 — grid 3D·blurred 2D, 없으면 사슬의 빈 텍스처).
struct LocalExposureReads {
    GraphTexture grid{};
    GraphTexture blurred{};
};

// 축소 pass 하나다(51.4.2절 PP1b1): input 사각형(min·크기, 텍스처 크기)에서 outputSize 원점
// 사각형으로. exposure는 threshold가 있을 때만 읽지만 늘 묶는다.
struct DownsampleStep {
    GraphTexture input{};
    IntVec2 inputMin;
    IntVec2 inputSize;
    IntVec2 inputExtent;
    IntVec2 outputSize;
    BloomDownsampleMode mode = BloomDownsampleMode::Bilinear;
    bool threshold = false;
    float thresholdValue = 0.0f;
    GraphTexture exposure{};
    // Basic 노출 log 휘도 알파를 넣을 때의 파라미터다(51.4.2절 PP1b2 — 사슬 첫 축소 단만).
    const EyeAdaptationParameters* logLuminance = nullptr;
    // 지역 노출 읽기 자리와 상수 블록(51.4.3절 PP1c2 — setup만 켬, 나머지는 빈 자리·0 블록)이다.
    LocalExposureReads local;
    LocalExposureConstants localExposure{};
    TraceScopeName* pass = nullptr;
    const char* name = "";
};

Result<GraphTexture> AddDownsample(RenderGraph& graph, const PostChainShaders& opened,
                                   const DownsampleStep& step, float oneOverPreExposure) noexcept {
    GraphTexture output{};
    auto write = CreateBloomTexture(graph, step.outputSize, step.name, output);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    PostComputeDispatch<BloomDownsampleConstants> dispatch;
    dispatch.pipeline = opened.bloomDownsample;
    dispatch.readSlots[0] = opened.bloomInputSlot;
    dispatch.readSlots[1] = opened.bloomExposureSlot;
    dispatch.readSlots[2] = opened.bloomGridSlot;
    dispatch.readSlots[3] = opened.bloomBlurredSlot;
    dispatch.reads[0] = step.input;
    dispatch.reads[1] = step.exposure;
    dispatch.reads[2] = step.local.grid;
    dispatch.reads[3] = step.local.blurred;
    dispatch.readCount = 4;
    dispatch.target = write.Value();
    dispatch.hasBlock = true;
    dispatch.blockSlot = opened.bloomLocalExposureSlot;
    dispatch.localExposure = step.localExposure;
    dispatch.groups =
        GroupCountFor(static_cast<uint32>(step.outputSize.x),
                      static_cast<uint32>(step.outputSize.y), BloomGroupSide, BloomGroupSide);
    dispatch.what = step.name;
    dispatch.constants.sourceRect = {step.inputMin.x, step.inputMin.y, step.inputSize.x,
                                     step.inputSize.y};
    dispatch.constants.extents = {
        static_cast<float>(step.inputExtent.x), static_cast<float>(step.inputExtent.y),
        static_cast<float>(step.outputSize.x), static_cast<float>(step.outputSize.y)};
    dispatch.constants.control = {static_cast<float>(static_cast<uint32>(step.mode)),
                                  step.threshold ? 1.0f : 0.0f, step.thresholdValue,
                                  oneOverPreExposure};
    dispatch.constants.luminance = {static_cast<float>(PostBloomLuminanceWeights[0]),
                                    static_cast<float>(PostBloomLuminanceWeights[1]),
                                    static_cast<float>(PostBloomLuminanceWeights[2]), 0.0f};
    if (step.logLuminance != nullptr) {
        dispatch.constants.logLuminance = {1.0f,
                                           static_cast<float>(step.logLuminance->histogramScale),
                                           static_cast<float>(step.logLuminance->histogramBias),
                                           static_cast<float>(step.logLuminance->luminanceMin)};
        dispatch.constants.exposureWeights = ExposureWeightsConstant(*step.logLuminance);
    }

    if (auto added = AddBloomCompute(graph, *step.pass, dispatch); !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(output);
}

// 사슬 단 1부터를 mode 갈래(UE r.PostProcessing.DownsampleChainQuality — 기본 넷 평균)로
// 채운다(UE FTextureDownsampleChain::Init — 단 0은 채워져 있다). sizes[i]는 단 i 크기다.
// logLuminance가 있으면 단 1이 알파에 Basic 노출 log 휘도를 넣는다(UE bLogLumaInAlpha — 51.4.2절
// PP1b2).
Result<void> AddDownsampleChain(RenderGraph& graph, const PostChainShaders& opened,
                                GraphTexture (&chain)[PostSceneChainStageCount],
                                const IntVec2 (&sizes)[PostSceneChainStageCount],
                                GraphTexture exposure, const LocalExposureReads& empty,
                                TraceScopeName& pass, const char* name, float oneOverPreExposure,
                                BloomDownsampleMode mode,
                                const EyeAdaptationParameters* logLuminance = nullptr) noexcept {
    for (uint32 stage = 1; stage < PostSceneChainStageCount; ++stage) {
        DownsampleStep step;
        step.input = chain[stage - 1];
        step.inputSize = sizes[stage - 1];
        step.inputExtent = sizes[stage - 1];
        step.outputSize = sizes[stage];
        step.mode = mode;
        step.exposure = exposure;
        step.logLuminance = stage == 1 ? logLuminance : nullptr;
        step.local = empty;
        step.pass = &pass;
        step.name = name;
        auto added = AddDownsample(graph, opened, step, oneOverPreExposure);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        chain[stage] = added.Value();
    }

    return Result<void>::Success();
}

// Gaussian blur 한 쌍이다(29.7절 — UE AddGaussianBlurPass): 가로(additive 없음, 가중 배율
// 1) → 세로(tint, additive가 null이 아니면 그 텍스처를 더함). 두 pass 모두 단 크기다 — UE
// r.FastBlurThreshold의 반 너비 가로 pass는 쓰지 않는다(29.7절 bloom 안정). mirror면 표본을
// mirror 주소로 한다(51.4.3절 PP1c1 — UE UseMirrorAddressMode, 아니면 경계 밖 0).
struct GaussianBlurStep {
    GraphTexture filter{};
    IntVec2 size;
    double radius = 0.0;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    GraphTexture additive{};
    IntVec2 additiveSize;
    // additive가 없을 때 묶는 빈 1×1이다(셰이더는 읽지 않는다).
    GraphTexture empty{};
    bool mirror = false;
    TraceScopeName* pass = nullptr;
    const char* nameX = "";
    const char* nameY = "";
};

Result<GraphTexture> AddGaussianBlur(RenderGraph& graph, const PostChainShaders& opened,
                                     const GaussianBlurStep& step) noexcept {
    const double maximumRadius = static_cast<double>(PostBloomMaxSamples - 1);
    const double clamped = math::Clamp(step.radius, PostBloomMinRadius, maximumRadius);
    const float integerRadius = static_cast<float>(math::Min(math::Ceil(clamped), maximumRadius));
    const float inverseX = 1.0f / static_cast<float>(step.size.x);
    const float inverseY = 1.0f / static_cast<float>(step.size.y);
    const float mirror = step.mirror ? 1.0f : 0.0f;

    GraphTexture horizontal{};
    auto horizontalWrite = CreateBloomTexture(graph, step.size, step.nameX, horizontal);
    if (!horizontalWrite) {
        return Result<GraphTexture>::Failure(horizontalWrite.Error());
    }

    PostComputeDispatch<BloomBlurConstants> blurX;
    blurX.pipeline = opened.bloomBlur;
    blurX.readSlots[0] = opened.bloomFilterSlot;
    blurX.readSlots[1] = opened.bloomAdditiveSlot;
    blurX.reads[0] = step.filter;
    blurX.reads[1] = step.empty;
    blurX.readCount = 2;
    blurX.target = horizontalWrite.Value();
    blurX.groups = GroupCountFor(static_cast<uint32>(step.size.x), static_cast<uint32>(step.size.y),
                                 BloomGroupSide, BloomGroupSide);
    blurX.what = step.nameX;
    blurX.constants.sizes = {static_cast<float>(step.size.x), static_cast<float>(step.size.y),
                             static_cast<float>(step.size.x), static_cast<float>(step.size.y)};
    blurX.constants.kernel = {inverseX, 0.0f, static_cast<float>(clamped), integerRadius};
    blurX.constants.tint = {1.0f, 1.0f, 1.0f, 0.0f};
    blurX.constants.additive = {1.0f, 1.0f, mirror, 0.0f};
    if (auto added = AddBloomCompute(graph, *step.pass, blurX); !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    GraphTexture vertical{};
    auto verticalWrite = CreateBloomTexture(graph, step.size, step.nameY, vertical);
    if (!verticalWrite) {
        return Result<GraphTexture>::Failure(verticalWrite.Error());
    }

    const bool additive = !step.additive.IsNull();
    PostComputeDispatch<BloomBlurConstants> blurY = blurX;
    blurY.reads[0] = horizontal;
    blurY.reads[1] = additive ? step.additive : step.empty;
    blurY.target = verticalWrite.Value();
    blurY.groups = GroupCountFor(static_cast<uint32>(step.size.x), static_cast<uint32>(step.size.y),
                                 BloomGroupSide, BloomGroupSide);
    blurY.what = step.nameY;
    blurY.constants.sizes = {static_cast<float>(step.size.x), static_cast<float>(step.size.y),
                             static_cast<float>(step.size.x), static_cast<float>(step.size.y)};
    blurY.constants.kernel = {0.0f, inverseY, static_cast<float>(clamped), integerRadius};
    blurY.constants.tint = {step.tint[0], step.tint[1], step.tint[2], additive ? 1.0f : 0.0f};
    blurY.constants.additive = {additive ? static_cast<float>(step.additiveSize.x) : 1.0f,
                                additive ? static_cast<float>(step.additiveSize.y) : 1.0f, mirror,
                                0.0f};
    if (auto added = AddBloomCompute(graph, *step.pass, blurY); !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(vertical);
}

// convolution bloom의 사슬 쪽 값이다. local이 null이면 지역 노출을 곱하지 않는다.
struct ConvolutionBloomStep {
    float oneOverPreExposure = 1.0f;
    GraphTexture noExposure{};
    LocalExposureReads emptyLocal;
    const LocalExposureReads* local = nullptr;
    LocalExposureConstants localExposure{};
};

// convolution bloom(51.8.11절 PP5c)이다: 입력 고르기 → 줄이기 → 지역 노출 → 커널 준비(전에 준비한
// 것이 없으면) → 합성곱. 결과는 outputs의 bloom·bloomSize·bloomApply·bloomKernel이다.
Result<void> AddConvolutionBloom(RenderGraph& graph, PipelineCache& cache,
                                 const PostChainShaders& opened, const PostChainInputs& chain,
                                 const PostConvolutionBloomInputs& bloom,
                                 const ConvolutionBloomStep& step,
                                 PostChainOutputs& outputs) noexcept {
    const ConvolutionBloomPlan& plan = bloom.plan;
    ConvolutionBloomSource source;
    source.texture = chain.sceneColor;
    source.rectMin = chain.viewRectMin;
    IntVec2 size = chain.renderSize;
    IntVec2 extent = chain.sceneColorExtent;
    if (plan.sourceExponent > 0) {
        source.texture = plan.sourceExponent == 1   ? outputs.halfResSceneColor
                         : plan.sourceExponent == 2 ? outputs.quarterResSceneColor
                                                    : outputs.eighthResSceneColor;
        source.rectMin = IntVec2(0, 0);
        size = PostDownscaledSize(chain.viewRectMin, chain.renderSize, plan.sourceExponent);
        extent = size;
    }

    const auto process = [&](BloomDownsampleMode mode, const LocalExposureReads& local,
                             GraphTexture exposure, TraceScopeName& pass,
                             const char* name) noexcept -> Result<void> {
        DownsampleStep downsample;
        downsample.input = source.texture;
        downsample.inputMin = source.rectMin;
        downsample.inputSize = size;
        downsample.inputExtent = extent;
        downsample.outputSize = plan.imageSize;
        downsample.mode = mode;
        downsample.exposure = exposure;
        downsample.local = local;
        if (mode == BloomDownsampleMode::Setup) {
            downsample.localExposure = step.localExposure;
        }

        downsample.pass = &pass;
        downsample.name = name;
        auto output = AddDownsample(graph, opened, downsample, step.oneOverPreExposure);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        source.texture = output.Value();
        source.rectMin = IntVec2(0, 0);
        size = plan.imageSize;
        extent = plan.imageSize;
        return Result<void>::Success();
    };

    if (size.x != plan.imageSize.x || size.y != plan.imageSize.y) {
        if (auto added = process(BloomDownsampleMode::Bilinear, step.emptyLocal, step.noExposure,
                                 BloomDownsamplePassName, "BloomConvolutionInput");
            !added) {
            return added;
        }
    }

    if (step.local != nullptr) {
        if (auto added = process(BloomDownsampleMode::Setup, *step.local, outputs.exposure,
                                 BloomSetupPassName, "BloomSetup");
            !added) {
            return added;
        }

        outputs.bloomSetup = source.texture;
    }

    outputs.bloomKernel = bloom.prepared;
    if (!outputs.bloomKernel.Present()) {
        PostLensTexture kernel = bloom.kernel;
        if (!kernel.Present()) {
            auto builtin = AddBuiltinBloomKernel(graph);
            if (!builtin) {
                return Result<void>::Failure(builtin.Error());
            }

            kernel = builtin.Value();
        }

        auto prepared =
            AddBloomKernelPasses(graph, cache, *bloom.shaderSet, *bloom.shaders, plan, kernel);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        outputs.bloomKernel = prepared.Value();
    }

    auto result = AddConvolutionBloomPasses(graph, cache, *bloom.shaderSet, *bloom.shaders, plan,
                                            *chain.settings, outputs.bloomKernel, source);
    if (!result) {
        return Result<void>::Failure(result.Error());
    }

    outputs.bloom = result.Value().bloom;
    outputs.bloomApply = result.Value().apply;
    outputs.bloomSize = plan.imageSize;
    return Result<void>::Success();
}

// bloom(29.7절): 축소 사슬 6단(장면 사슬 또는 setup 사슬 — 51.4.2절 PP1b1) → 작은 단부터 가로·세로
// blur(세로가 앞 단을 더함). 1단 크기 결과를 돌려준다. 모든 단 크기가 0이면 null이다.
Result<GraphTexture> AddBloomPasses(RenderGraph& graph, const PostChainShaders& opened,
                                    const BloomPlan& plan,
                                    const GraphTexture (&chain)[PostBloomStageCount]) noexcept {
    // additive가 없을 때 묶는 빈 1×1이다(표지 0 — 셰이더는 읽지 않는다).
    auto empty = AddEmptyTexture(graph, 1, PostBloomFormat, "BloomAdditiveEmpty");
    if (!empty) {
        return Result<GraphTexture>::Failure(empty.Error());
    }

    GraphTexture result{};
    IntVec2 resultSize;
    for (uint32 step = 0; step < PostBloomStageCount; ++step) {
        const uint32 stage = PostBloomStageCount - 1 - step;
        const BloomStagePlan& stagePlan = plan.stages[stage];
        if (!stagePlan.blurred) {
            continue;
        }

        GaussianBlurStep blur;
        blur.filter = chain[stage];
        blur.size = stagePlan.size;
        blur.radius = stagePlan.radius;
        for (uint32 channel = 0; channel < 3; ++channel) {
            blur.tint[channel] = stagePlan.tint[channel];
        }

        blur.additive = result;
        blur.additiveSize = resultSize;
        blur.empty = empty.Value();
        blur.pass = &BloomBlurPassName;
        blur.nameX = "BloomX";
        blur.nameY = "BloomY";
        auto blurred = AddGaussianBlur(graph, opened, blur);
        if (!blurred) {
            return Result<GraphTexture>::Failure(blurred.Error());
        }

        result = blurred.Value();
        resultSize = stagePlan.size;
    }

    return Result<GraphTexture>::Success(result);
}

// 사슬 한 pass의 출력이다(29.8절): 표시 대상(스왑체인·출력 텍스처의 출력 사각형) 또는 LDR 중간.
struct PostStageTarget {
    bool display = false;
    GraphTexture texture{};
    graphics::PixelFormat format = PostLdrFormat;
    IntVec2 min;
    IntVec2 size;
    GraphLoadAction load = GraphLoadAction::Clear;
};

// exposure fusion 입력이다(51.4.4절 PP1d — UE AddLocalExposureFusionPass).
struct ExposureFusionStep {
    GraphTexture sceneColor{};
    IntVec2 sceneMin;
    IntVec2 renderSize;
    IntVec2 sceneExtent;
    GraphTexture exposure{};
    const PostSettings* settings = nullptr;
    const EyeAdaptationParameters* eye = nullptr;
    const LocalExposureParameters* local = nullptr;
    float targetLuminance = DefaultExposureFusionTargetLuminance;
    int32 levels = DefaultExposureFusionLevels;
    float oneOverPreExposure = 1.0f;
};

// exposure fusion이다: setup(노출 셋·정규화 가중) → 두 피라미드(BloomDownsample High — UE
// FTextureDownsampleChain::Init, EDownsampleQuality::High) → 굵은 단부터 Laplacian 섞기. 결과는 단
// 0(renderSize, 원점 사각형) x다. outputs의 exposureFusion* 칸을 채운다.
Result<void> AddExposureFusion(RenderGraph& graph, const PostChainShaders& opened,
                               const ExposureFusionStep& step, PostChainOutputs& outputs) noexcept {
    const uint32 count = ExposureFusionMipCount(step.sceneExtent, step.levels);
    IntVec2 sizes[ExposureFusionMaxLevels];
    if (count == 0 || !ExposureFusionChainSizes(step.sceneMin, step.renderSize, count,
                                                Span<IntVec2>(sizes, ExposureFusionMaxLevels))) {
        Log::Error(LogRenderer,
                   "Renderer exposure fusion has no pyramid for scene color {Width}x{Height}; the "
                   "view is not displayed",
                   step.sceneExtent.x, step.sceneExtent.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 축소 단의 노출·지역 노출 자리와 가장 굵은 단의 굵은 자리는 빈 텍스처다(셰이더는 읽지 않는다).
    auto emptyExposure =
        AddEmptyTexture(graph, 1, PostExposureFormat, "LocalExposureFusionExposureEmpty");
    auto emptyGrid =
        AddEmptyTexture(graph, 1, LocalExposureGridFormat, "LocalExposureFusionGridEmpty",
                        graphics::TextureDimension::Texture3D);
    auto emptyBlurred =
        AddEmptyTexture(graph, 1, PostBloomFormat, "LocalExposureFusionBlurredEmpty");
    auto emptyCoarser =
        AddEmptyTexture(graph, 1, PostBloomFormat, "LocalExposureFusionCoarserEmpty");
    auto emptyPrevious =
        AddEmptyTexture(graph, 1, PostBloomFormat, "LocalExposureFusionPreviousEmpty");
    if (!emptyExposure || !emptyGrid || !emptyBlurred || !emptyCoarser || !emptyPrevious) {
        const Result<GraphTexture>* empties[] = {&emptyExposure, &emptyGrid, &emptyBlurred,
                                                 &emptyCoarser, &emptyPrevious};
        for (const Result<GraphTexture>* empty : empties) {
            if (!*empty) {
                return Result<void>::Failure(empty->Error());
            }
        }
    }

    GraphTexture exposures[ExposureFusionMaxLevels]{};
    GraphTexture weights[ExposureFusionMaxLevels]{};
    {
        auto exposuresWrite =
            CreateBloomTexture(graph, sizes[0], "LocalExposureFusionExposures", exposures[0]);
        if (!exposuresWrite) {
            return Result<void>::Failure(exposuresWrite.Error());
        }

        auto weightsWrite =
            CreateBloomTexture(graph, sizes[0], "LocalExposureFusionWeights", weights[0]);
        if (!weightsWrite) {
            return Result<void>::Failure(weightsWrite.Error());
        }

        const PostSettings& settings = *step.settings;
        PostComputeDispatch<LocalExposureFusionSetupConstants> dispatch;
        dispatch.pipeline = opened.fusionSetup;
        dispatch.readSlots[0] = opened.fusionSetupSceneSlot;
        dispatch.readSlots[1] = opened.fusionSetupExposureSlot;
        dispatch.reads[0] = step.sceneColor;
        dispatch.reads[1] = step.exposure;
        dispatch.readCount = 2;
        dispatch.target = exposuresWrite.Value();
        dispatch.target2 = weightsWrite.Value();
        dispatch.groups =
            GroupCountFor(static_cast<uint32>(sizes[0].x), static_cast<uint32>(sizes[0].y),
                          BloomGroupSide, BloomGroupSide);
        dispatch.what = "exposure fusion setup";
        dispatch.constants.rect = {step.sceneMin.x, step.sceneMin.y, step.renderSize.x,
                                   step.renderSize.y};
        dispatch.constants.film = {settings.filmSlope, settings.filmToe, settings.filmShoulder,
                                   settings.filmBlackClip};
        dispatch.constants.fusion = {settings.filmWhiteClip, step.targetLuminance,
                                     static_cast<float>(step.local->highlightContrast),
                                     static_cast<float>(step.local->shadowContrast)};
        dispatch.constants.luminance = {0.0f, static_cast<float>(step.eye->luminanceMin),
                                        step.oneOverPreExposure, 0.0f};
        dispatch.constants.exposureWeights = ExposureWeightsConstant(*step.eye);
        GraphPassAccesses accesses(graph);
        accesses.Texture(step.sceneColor, graphics::ResourceAccess::SrvCompute)
            .Texture(step.exposure, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute)
            .TextureView(dispatch.target2, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(LocalExposureFusionSetupPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    LocalExposureReads emptyLocal;
    emptyLocal.grid = emptyGrid.Value();
    emptyLocal.blurred = emptyBlurred.Value();
    for (uint32 stage = 1; stage < count; ++stage) {
        GraphTexture* pyramids[2] = {exposures, weights};
        const char* names[2] = {"LocalExposureFusionExposuresDown",
                                "LocalExposureFusionWeightsDown"};
        for (uint32 which = 0; which < 2; ++which) {
            DownsampleStep down;
            down.input = pyramids[which][stage - 1];
            down.inputSize = sizes[stage - 1];
            down.inputExtent = sizes[stage - 1];
            down.outputSize = sizes[stage];
            down.mode = BloomDownsampleMode::High;
            down.exposure = emptyExposure.Value();
            down.local = emptyLocal;
            down.pass = &LocalExposureFusionDownsamplePassName;
            down.name = names[which];
            auto added = AddDownsample(graph, opened, down, step.oneOverPreExposure);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            pyramids[which][stage] = added.Value();
        }
    }

    GraphTexture previous{};
    for (uint32 index = count; index > 0; --index) {
        const uint32 stage = index - 1;
        const bool laplacian = stage + 1 < count;
        GraphTexture result{};
        auto write = CreateBloomTexture(graph, sizes[stage], "LocalExposureFusionResult", result);
        if (!write) {
            return Result<void>::Failure(write.Error());
        }

        PostComputeDispatch<LocalExposureFusionBlendConstants> dispatch;
        dispatch.pipeline = opened.fusionBlend;
        dispatch.readSlots[0] = opened.fusionBlendExposuresSlot;
        dispatch.readSlots[1] = opened.fusionBlendWeightsSlot;
        dispatch.readSlots[2] = opened.fusionBlendCoarserSlot;
        dispatch.readSlots[3] = opened.fusionBlendPreviousSlot;
        dispatch.reads[0] = exposures[stage];
        dispatch.reads[1] = weights[stage];
        dispatch.reads[2] = laplacian ? exposures[stage + 1] : emptyCoarser.Value();
        dispatch.reads[3] = laplacian ? previous : emptyPrevious.Value();
        dispatch.readCount = 4;
        dispatch.target = write.Value();
        dispatch.groups =
            GroupCountFor(static_cast<uint32>(sizes[stage].x), static_cast<uint32>(sizes[stage].y),
                          BloomGroupSide, BloomGroupSide);
        dispatch.what = "exposure fusion blend";
        dispatch.constants.size = {static_cast<uint32>(sizes[stage].x),
                                   static_cast<uint32>(sizes[stage].y),
                                   laplacian ? static_cast<uint32>(sizes[stage + 1].x) : 0u,
                                   laplacian ? static_cast<uint32>(sizes[stage + 1].y) : 0u};
        dispatch.constants.control = {laplacian ? 1u : 0u, 0u, 0u, 0u};
        if (auto added = AddBloomCompute(graph, LocalExposureFusionBlendPassName, dispatch);
            !added) {
            return Result<void>::Failure(added.Error());
        }

        previous = result;
    }

    outputs.exposureFusionExposures = exposures[0];
    outputs.exposureFusionWeights = weights[0];
    outputs.exposureFusion = previous;
    outputs.exposureFusionLevels = count;
    return Result<void>::Success();
}

Result<PostStageTarget> CreateLdrTarget(RenderGraph& graph, IntVec2 size,
                                        graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return Result<PostStageTarget>::Failure(texture.Error());
    }

    PostStageTarget target;
    target.texture = texture.Value();
    target.format = format;
    target.min = IntVec2(0, 0);
    target.size = size;
    target.load = GraphLoadAction::Clear;
    return Result<PostStageTarget>::Success(target);
}

void AddStageTarget(GraphPassAccesses& accesses, const PostChainInputs& inputs,
                    const PostStageTarget& target) noexcept {
    if (target.display && !inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, target.load, inputs.clear);
        return;
    }

    GraphColorTarget color;
    color.texture = target.display ? inputs.outputTexture : target.texture;
    color.load = target.load;
    color.clear = inputs.clear;
    accesses.ColorTarget(color);
}

graphics::Viewport StageViewport(const PostStageTarget& target) noexcept {
    return graphics::Viewport{static_cast<float>(target.min.x),
                              static_cast<float>(target.min.y),
                              static_cast<float>(target.size.x),
                              static_cast<float>(target.size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect StageScissor(const PostStageTarget& target) noexcept {
    return graphics::ScissorRect{
        static_cast<uint32>(target.min.x), static_cast<uint32>(target.min.y),
        static_cast<uint32>(target.size.x), static_cast<uint32>(target.size.y)};
}

// LDR 입력 하나를 읽는 전체 화면 pass(FXAA·upscale)다.
template <class Constants>
Result<void> AddLdrStage(RenderGraph& graph, PipelineCache& cache, TraceScopeName& name,
                         const GraphicsPipelineRequest& request, uint32 slot, GraphTexture input,
                         const PostChainInputs& inputs, const PostStageTarget& target,
                         const Constants& constants) noexcept {
    GraphPassAccesses accesses(graph);
    accesses.Texture(input, graphics::ResourceAccess::SrvGraphics);
    AddStageTarget(accesses, inputs, target);
    const graphics::Viewport viewport = StageViewport(target);
    const graphics::ScissorRect scissor = StageScissor(target);
    const char* const passName = name.Name();
    auto added = graph.AddFullscreenPass(
        name, GraphPassFlags::None, accesses, cache, WithColorFormat(request, target.format),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, pass.Texture(input));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer post {Pass} constants could not be set",
                           passName);
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

// 지역 노출 가시화 입력이다(51.4.5절 PP1e2 — UE FVisualizeLocalExposureInputs): tone map 앞 HDR
// 장면 색(view 사각형), tone map·FXAA 뒤 LDR(render 크기 원점 사각형), 노출, grid·blurred(없으면 빈
// 자리), fusion 결과·노출 셋·가중(없으면 빈 2D), 방식과 상관없이 모든 칸을 채운 상수 블록이다.
struct VisualizeLocalExposureStep {
    GraphTexture hdr{};
    IntVec2 hdrMin;
    IntVec2 hdrSize;
    IntVec2 hdrExtent;
    GraphTexture ldr{};
    IntVec2 renderSize;
    GraphTexture exposure{};
    LocalExposureReads reads;
    GraphTexture fusion{};
    GraphTexture exposures{};
    GraphTexture weights{};
    LocalExposureConstants block{};
    float oneOverPreExposure = 1.0f;
};

// 가시화 PS 한 번이다(UE Visualize 람다 — 출력 사각형 = target). alpha는 출력 a다.
Result<void> AddVisualizeLocalExposureDraw(RenderGraph& graph, PipelineCache& cache,
                                           const PostChainShaders& opened,
                                           const PostChainInputs& inputs,
                                           const VisualizeLocalExposureStep& step,
                                           LocalExposureVisualizationMode mode,
                                           const PostStageTarget& target, float alpha) noexcept {
    VisualizeLocalExposureConstants constants{};
    constants.area = {target.min.x, target.min.y, static_cast<int32>(mode), 0};
    constants.target = {static_cast<float>(target.size.x), static_cast<float>(target.size.y),
                        step.oneOverPreExposure, target.display ? 1.0f : 0.0f};
    constants.scene = {step.hdrMin.x, step.hdrMin.y, step.hdrSize.x, step.hdrSize.y};
    constants.extents = {static_cast<float>(step.hdrExtent.x), static_cast<float>(step.hdrExtent.y),
                         static_cast<float>(step.renderSize.x),
                         static_cast<float>(step.renderSize.y)};
    constants.fusion = {static_cast<float>(step.renderSize.x),
                        static_cast<float>(step.renderSize.y), alpha, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.Texture(step.hdr, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.ldr, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.exposure, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.reads.grid, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.reads.blurred, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.fusion, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.exposures, graphics::ResourceAccess::SrvGraphics)
        .Texture(step.weights, graphics::ResourceAccess::SrvGraphics);
    AddStageTarget(accesses, inputs, target);
    const graphics::Viewport viewport = StageViewport(target);
    const graphics::ScissorRect scissor = StageScissor(target);
    const GraphTexture reads[] = {step.hdr,           step.ldr,    step.exposure,  step.reads.grid,
                                  step.reads.blurred, step.fusion, step.exposures, step.weights};
    const uint32 slots[] = {opened.visualizeHdrSlot,       opened.visualizeLdrSlot,
                            opened.visualizeExposureSlot,  opened.visualizeGridSlot,
                            opened.visualizeBlurredSlot,   opened.visualizeFusionSlot,
                            opened.visualizeExposuresSlot, opened.visualizeWeightsSlot};
    static_assert(sizeof(reads) / sizeof(reads[0]) == sizeof(slots) / sizeof(slots[0]));
    const uint32 blockSlot = opened.visualizeLocalExposureSlot;
    const LocalExposureConstants block = step.block;
    auto added = graph.AddFullscreenPass(
        VisualizeLocalExposurePassName, GraphPassFlags::None, accesses, cache,
        WithColorFormat(opened.visualizeRequest, target.format),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            for (uint32 index = 0; index < sizeof(slots) / sizeof(slots[0]); ++index) {
                commands.SetTexture(graphics::ShaderStage::Pixel, slots[index],
                                    pass.Texture(reads[index]));
            }

            if (!commands.SetConstantData(
                    graphics::ShaderStage::Pixel, blockSlot,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&block), sizeof(block)))) {
                Log::Error(LogRenderer,
                           "Renderer local exposure visualization constants could not be set; the "
                           "pass draws with unset local exposure constants");
            }

            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer,
                           "Renderer local exposure visualization draw constants could not be set");
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

// Overview 칸 하나를 중간에 섞는다(UE AddVisualizeBufferPass 칸 그리기 — CW_RGB SourceAlpha·
// InverseSourceAlpha, 칸 사각형 viewport).
Result<void> AddVisualizeBufferTile(RenderGraph& graph, PipelineCache& cache,
                                    const PostChainShaders& opened, GraphTexture tile,
                                    IntVec2 tileTextureSize, GraphTexture output,
                                    graphics::PixelFormat format, IntVec2 tileMin,
                                    IntVec2 tileSize) noexcept {
    VisualizeBufferConstants constants{};
    constants.area = {tileMin.x, tileMin.y, tileSize.x, tileSize.y};
    constants.source = {static_cast<float>(tileTextureSize.x),
                        static_cast<float>(tileTextureSize.y), 0.0f, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.Texture(tile, graphics::ResourceAccess::SrvGraphics);
    GraphColorTarget color;
    color.texture = output;
    color.load = GraphLoadAction::Load;
    accesses.ColorTarget(color);
    PostStageTarget target;
    target.min = tileMin;
    target.size = tileSize;
    const graphics::Viewport viewport = StageViewport(target);
    const graphics::ScissorRect scissor = StageScissor(target);
    const uint32 slot = opened.visualizeBufferInputSlot;
    auto added = graph.AddFullscreenPass(
        VisualizeBufferPassName, GraphPassFlags::None, accesses, cache,
        WithColorFormat(opened.visualizeBufferRequest, format),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, pass.Texture(tile));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer,
                           "Renderer visualize buffer tile constants could not be set");
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

// 사슬의 장면 색(chain — TAA 뒤)을 흐린 새 텍스처(chain.renderSize 크기, 원점부터)를 만든다.
Result<GraphTexture> AddChainMotionBlur(RenderGraph& graph, PipelineCache& cache,
                                        const PostChainInputs& inputs,
                                        const PostChainInputs& chain) noexcept {
    const PostMotionBlurInputs& source = *inputs.motionBlur;
    if (source.shaders == nullptr || source.shaderSet == nullptr || source.view == nullptr) {
        Log::Error(LogRenderer, "Renderer post chain motion blur has no shaders or view; the view "
                                "is not displayed");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const MotionBlurPlan plan =
        PlanMotionBlur(*source.view, inputs.renderSize, chain.renderSize, source.timeScale);
    MotionBlurInputs blur;
    blur.sceneColor = chain.sceneColor;
    blur.colorExtent = chain.sceneColorExtent;
    blur.colorRectMin = chain.viewRectMin;
    blur.sceneDepth = source.depth;
    blur.velocity = source.velocity;
    blur.viewRectMin = inputs.viewRectMin;
    blur.depthTransform = ComputeInvDeviceZToWorldZTransform(source.view->viewToClipNoJitter);
    blur.clipToPrevClip = source.clipToPrevClip;
    blur.propagateAlpha = inputs.settings->propagateAlpha;
    blur.lensDistortionLut = inputs.lensDistortionLut;
    blur.lensDistortionLutSize = inputs.lensDistortion.lutSize;
    blur.plan = &plan;
    return AddMotionBlurPasses(graph, cache, *source.shaderSet, *source.shaders, blur);
}

// AfterMotionBlur 분리 색(translucency)을 사슬의 장면 색(chain — 원점 사각형, 텍스처가 사각형
// 크기)에 얹은 새 텍스처를 만든다.
Result<GraphTexture> AddChainTranslucencyCompose(RenderGraph& graph, const PostChainShaders& opened,
                                                 const PostChainInputs& inputs,
                                                 const PostMaterialImage& translucency,
                                                 const PostChainInputs& chain) noexcept {
    const uint32 width = static_cast<uint32>(chain.renderSize.x);
    const uint32 height = static_cast<uint32>(chain.renderSize.y);
    auto composed = CreatePostTexture(graph, graphics::TextureDimension::Texture2D, width, height,
                                      1, RendererSceneColorFormat, "SceneColorAfterMotionBlur");
    if (!composed) {
        return composed;
    }

    auto write = WriteView(graph, composed.Value());
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    PostComputeDispatch<PostTranslucencyComposeConstants> dispatch;
    dispatch.pipeline = opened.translucencyCompose;
    dispatch.readSlots[0] = opened.translucencyComposeSceneSlot;
    dispatch.readSlots[1] = opened.translucencyComposeColorSlot;
    dispatch.reads[0] = chain.sceneColor;
    dispatch.reads[1] = translucency.texture;
    dispatch.readCount = 2;
    dispatch.target = write.Value();
    dispatch.groups = GroupCountFor(width, height, PostTranslucencyComposeGroupSide,
                                    PostTranslucencyComposeGroupSide);
    dispatch.what = "translucency composition";
    dispatch.constants.sourceRect = {translucency.rect.min.x, translucency.rect.min.y,
                                     translucency.rect.size.x, translucency.rect.size.y};
    dispatch.constants.extents = {static_cast<float>(translucency.rect.extent.x),
                                  static_cast<float>(translucency.rect.extent.y),
                                  static_cast<float>(width), static_cast<float>(height)};
    dispatch.constants.alpha = {inputs.passthroughTranslucencyAlpha ? 1 : 0, 0, 0, 0};
    GraphPassAccesses accesses(graph);
    accesses.Texture(dispatch.reads[0], graphics::ResourceAccess::SrvCompute)
        .Texture(dispatch.reads[1], graphics::ResourceAccess::SrvCompute)
        .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        PostTranslucencyComposePassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [dispatch](GraphPassContext& pass) noexcept { ExecutePostCompute(pass, dispatch); });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return composed;
}

} // namespace

Result<void> OpenPostChain(Allocator& allocator, ShaderSet& shaders, PipelineCache& cache,
                           PostChainShaders& out) noexcept {
    out = PostChainShaders{};
    uint32 histogramEntry = 0;
    uint32 eyeEntry = 0;
    auto histogram = OpenCompute(shaders, cache, PostHistogramComputeType, PostHistogramTargetName,
                                 sizeof(PostHistogramConstants), histogramEntry);
    if (!histogram) {
        return Result<void>::Failure(histogram.Error());
    }

    // 진단 출력 판(51.4.6절 PP1f4 — 퍼뮤테이션 POST_HISTOGRAM_DEBUG_OUTPUT 1)이다.
    uint32 histogramDebugEntry = 0;
    auto histogramDebug = OpenCompute(shaders, cache, PostHistogramComputeType,
                                      PostHistogramTargetName, sizeof(PostHistogramConstants),
                                      histogramDebugEntry, PostHistogramDebugTargetName, 1);
    if (!histogramDebug) {
        return Result<void>::Failure(histogramDebug.Error());
    }

    auto eye =
        OpenCompute(shaders, cache, EyeAdaptationComputeType, EyeAdaptationTargetName,
                    sizeof(EyeAdaptationConstants), eyeEntry, AverageLocalExposureTargetName);
    if (!eye) {
        return Result<void>::Failure(eye.Error());
    }

    uint32 readbackEntry = 0;
    auto readback = OpenCompute(shaders, cache, PostExposureReadbackComputeType,
                                PostExposureReadbackTargetName, 0, readbackEntry);
    if (!readback) {
        return Result<void>::Failure(readback.Error());
    }

    uint32 basicEntry = 0;
    auto basic = OpenCompute(shaders, cache, BasicEyeAdaptationComputeType, EyeAdaptationTargetName,
                             sizeof(BasicEyeAdaptationConstants), basicEntry,
                             AverageLocalExposureTargetName);
    if (!basic) {
        return Result<void>::Failure(basic.Error());
    }

    uint32 gridEntry = 0;
    auto grid =
        OpenCompute(shaders, cache, LocalExposureGridComputeType, LocalExposureGridTargetName,
                    sizeof(LocalExposureGridConstants), gridEntry);
    if (!grid) {
        return Result<void>::Failure(grid.Error());
    }

    uint32 logEntry = 0;
    auto logLuminance = OpenCompute(shaders, cache, LocalExposureLogLuminanceComputeType,
                                    LocalExposureLogLuminanceTargetName,
                                    sizeof(LocalExposureLogLuminanceConstants), logEntry);
    if (!logLuminance) {
        return Result<void>::Failure(logLuminance.Error());
    }

    uint32 fusionSetupEntry = 0;
    auto fusionSetup =
        OpenCompute(shaders, cache, LocalExposureFusionSetupComputeType, FusionExposuresName,
                    sizeof(LocalExposureFusionSetupConstants), fusionSetupEntry, FusionWeightsName);
    if (!fusionSetup) {
        return Result<void>::Failure(fusionSetup.Error());
    }

    uint32 fusionBlendEntry = 0;
    auto fusionBlend =
        OpenCompute(shaders, cache, LocalExposureFusionBlendComputeType, FusionResultName,
                    sizeof(LocalExposureFusionBlendConstants), fusionBlendEntry);
    if (!fusionBlend) {
        return Result<void>::Failure(fusionBlend.Error());
    }

    PostColorShaders color;
    if (auto openedColor = OpenPostColor(allocator, shaders, color); !openedColor) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs the color lookup table shaders in the engine shader "
                   "set (recook the engine shaders): {Error}",
                   ErrorCodeName(openedColor.Error()));
        return openedColor;
    }

    uint32 downsampleEntry = 0;
    uint32 blurEntry = 0;
    auto downsample = OpenCompute(shaders, cache, BloomDownsampleComputeType, BloomTargetName,
                                  sizeof(BloomDownsampleConstants), downsampleEntry);
    if (!downsample) {
        return Result<void>::Failure(downsample.Error());
    }

    auto blur = OpenCompute(shaders, cache, BloomBlurComputeType, BloomTargetName,
                            sizeof(BloomBlurConstants), blurEntry);
    if (!blur) {
        return Result<void>::Failure(blur.Error());
    }

    auto tonemap = shaders.FindEntry(PostTonemapPixelType.hash, shader::NoVertexInputType);
    if (!tonemap) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs PostTonemapPixel in the engine shader set (recook "
                   "the engine shaders): {Error}",
                   ErrorCodeName(tonemap.Error()));
        return Result<void>::Failure(tonemap.Error());
    }

    auto request = FullscreenPipelineRequest(shaders, tonemap.Value(), RendererDisplayFormat);
    if (!request) {
        Log::Error(LogRenderer, "Renderer post tone map pipeline request failed: {Error}",
                   ErrorCodeName(request.Error()));
        return Result<void>::Failure(request.Error());
    }

    auto fxaaEntry = FindPixelEntry(shaders, PostFxaaPixelType.hash, "PostFxaaPixel");
    auto upscaleEntry = FindPixelEntry(shaders, PostUpscalePixelType.hash, "PostUpscalePixel");
    if (!fxaaEntry || !upscaleEntry) {
        return Result<void>::Failure(!fxaaEntry ? fxaaEntry.Error() : upscaleEntry.Error());
    }

    auto fxaaDisplay = FullscreenPipelineRequest(shaders, fxaaEntry.Value(), RendererDisplayFormat);
    auto upscaleDisplay =
        FullscreenPipelineRequest(shaders, upscaleEntry.Value(), RendererDisplayFormat);
    if (!fxaaDisplay || !upscaleDisplay) {
        Log::Error(LogRenderer, "Renderer post FXAA or upscale pipeline request failed");
        return Result<void>::Failure(!fxaaDisplay ? fxaaDisplay.Error() : upscaleDisplay.Error());
    }

    auto canvasEntry = FindPixelEntry(shaders, PostCanvasTextPixelType.hash, "PostCanvasTextPixel");
    if (!canvasEntry) {
        return Result<void>::Failure(canvasEntry.Error());
    }

    auto canvasDisplay =
        FullscreenPipelineRequest(shaders, canvasEntry.Value(), RendererDisplayFormat);
    if (!canvasDisplay) {
        Log::Error(LogRenderer, "Renderer post canvas text pipeline request failed");
        return Result<void>::Failure(canvasDisplay.Error());
    }

    auto canvasInput = FindSlot(shaders, canvasEntry.Value(), PostLdrColorName, "PostCanvasText");
    auto canvasFont = FindSlot(shaders, canvasEntry.Value(), MiniFontTextureName, "PostCanvasText");
    auto canvasLines = FindSlot(shaders, canvasEntry.Value(), CanvasLinesName, "PostCanvasText");
    auto canvasChars = FindSlot(shaders, canvasEntry.Value(), CanvasCharsName, "PostCanvasText");
    const Result<uint32>* canvasSlots[] = {&canvasInput, &canvasFont, &canvasLines, &canvasChars};
    for (const Result<uint32>* slot : canvasSlots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    auto visualizeEntry = FindPixelEntry(shaders, VisualizeLocalExposurePixelType.hash,
                                         "VisualizeLocalExposurePixel");
    auto bufferEntry =
        FindPixelEntry(shaders, VisualizeBufferPixelType.hash, "VisualizeBufferPixel");
    if (!visualizeEntry || !bufferEntry) {
        return Result<void>::Failure(!visualizeEntry ? visualizeEntry.Error()
                                                     : bufferEntry.Error());
    }

    auto visualizeDisplay =
        FullscreenPipelineRequest(shaders, visualizeEntry.Value(), RendererDisplayFormat);
    auto buffer = FullscreenPipelineRequest(shaders, bufferEntry.Value(), PostLdrFormat);
    if (!visualizeDisplay || !buffer) {
        Log::Error(LogRenderer, "Renderer local exposure visualization pipeline request failed");
        return Result<void>::Failure(!visualizeDisplay ? visualizeDisplay.Error() : buffer.Error());
    }

    const uint32 visualizeIndex = visualizeEntry.Value();
    const char* const visualizeType = "VisualizeLocalExposure";
    auto visualizeHdr =
        FindSlot(shaders, visualizeIndex, VisualizeHdrSceneColorName, visualizeType);
    auto visualizeScene = FindSlot(shaders, visualizeIndex, VisualizeSceneColorName, visualizeType);
    auto visualizeExposure = FindSlot(shaders, visualizeIndex, PostExposureName, visualizeType);
    auto visualizeGrid = FindSlot(shaders, visualizeIndex, LocalExposureGridName, visualizeType);
    auto visualizeBlurred =
        FindSlot(shaders, visualizeIndex, BlurredLogLuminanceName, visualizeType);
    auto visualizeFusion =
        FindSlot(shaders, visualizeIndex, VisualizeExposureFusionName, visualizeType);
    auto visualizeExposures =
        FindSlot(shaders, visualizeIndex, VisualizeExposuresName, visualizeType);
    auto visualizeWeights = FindSlot(shaders, visualizeIndex, VisualizeWeightsName, visualizeType);
    auto visualizeBlock = FindBlock(shaders, visualizeIndex, LocalExposureBlockName, visualizeType);
    auto bufferInput =
        FindSlot(shaders, bufferEntry.Value(), VisualizeBufferInputName, "VisualizeBuffer");
    const Result<uint32>* visualizeSlots[] = {
        &visualizeHdr,     &visualizeScene,  &visualizeExposure,  &visualizeGrid,
        &visualizeBlurred, &visualizeFusion, &visualizeExposures, &visualizeWeights,
        &visualizeBlock,   &bufferInput};
    for (const Result<uint32>* slot : visualizeSlots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    out.visualizeRequest = visualizeDisplay.Value();
    out.visualizeRequest.state.drawConstantBytes = sizeof(VisualizeLocalExposureConstants);
    out.visualizeHdrSlot = visualizeHdr.Value();
    out.visualizeLdrSlot = visualizeScene.Value();
    out.visualizeExposureSlot = visualizeExposure.Value();
    out.visualizeGridSlot = visualizeGrid.Value();
    out.visualizeBlurredSlot = visualizeBlurred.Value();
    out.visualizeFusionSlot = visualizeFusion.Value();
    out.visualizeExposuresSlot = visualizeExposures.Value();
    out.visualizeWeightsSlot = visualizeWeights.Value();
    out.visualizeLocalExposureSlot = visualizeBlock.Value();
    // 칸 섞기(UE TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>)다.
    graphics::ColorTargetBlend tileBlend = AlphaBlend();
    tileBlend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
    out.visualizeBufferRequest = buffer.Value();
    SetBlend(out.visualizeBufferRequest.state, tileBlend);
    out.visualizeBufferRequest.state.drawConstantBytes = sizeof(VisualizeBufferConstants);
    out.visualizeBufferInputSlot = bufferInput.Value();

    auto hdrEntry = FindPixelEntry(shaders, VisualizeHdrPixelType.hash, "VisualizeHdrPixel");
    if (!hdrEntry) {
        return Result<void>::Failure(hdrEntry.Error());
    }

    auto hdrLdr = FullscreenPipelineRequest(shaders, hdrEntry.Value(), PostLdrFormat);
    if (!hdrLdr) {
        Log::Error(LogRenderer, "Renderer HDR visualization pipeline request failed");
        return Result<void>::Failure(hdrLdr.Error());
    }

    uint32 reduceEntry = 0;
    auto reduce =
        OpenCompute(shaders, cache, PostHistogramReduceComputeType, PostHistogramReducedName,
                    sizeof(PostHistogramReduceConstants), reduceEntry);
    if (!reduce) {
        return Result<void>::Failure(reduce.Error());
    }

    const char* const hdrType = "VisualizeHdr";
    auto hdrLdrSlot = FindSlot(shaders, hdrEntry.Value(), VisualizeSceneColorName, hdrType);
    auto hdrSceneSlot = FindSlot(shaders, hdrEntry.Value(), VisualizeHdrSceneColorName, hdrType);
    auto hdrExposureSlot = FindSlot(shaders, hdrEntry.Value(), PostExposureName, hdrType);
    auto hdrHistogramSlot = FindSlot(shaders, hdrEntry.Value(), VisualizeHdrHistogramName, hdrType);
    auto hdrFontSlot = FindSlot(shaders, hdrEntry.Value(), MiniFontTextureName, hdrType);
    auto hdrIlluminanceSlot =
        FindSlot(shaders, hdrEntry.Value(), VisualizeHdrIlluminanceName, hdrType);
    auto reduceInputSlot =
        FindSlot(shaders, reduceEntry, VisualizeHdrHistogramName, "PostHistogramReduce");
    const Result<uint32>* hdrSlots[] = {&hdrLdrSlot,       &hdrSceneSlot, &hdrExposureSlot,
                                        &hdrHistogramSlot, &hdrFontSlot,  &hdrIlluminanceSlot,
                                        &reduceInputSlot};
    for (const Result<uint32>* slot : hdrSlots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    out.visualizeHdrRequest = hdrLdr.Value();
    out.visualizeHdrRequest.state.drawConstantBytes = sizeof(VisualizeHdrConstants);
    out.visualizeHdrLdrSlot = hdrLdrSlot.Value();
    out.visualizeHdrSceneSlot = hdrSceneSlot.Value();
    out.visualizeHdrExposureSlot = hdrExposureSlot.Value();
    out.visualizeHdrHistogramSlot = hdrHistogramSlot.Value();
    out.visualizeHdrFontSlot = hdrFontSlot.Value();
    out.visualizeHdrIlluminanceSlot = hdrIlluminanceSlot.Value();
    out.histogramReduce = reduce.Value();
    out.histogramReduceInputSlot = reduceInputSlot.Value();

    if (auto visualizeDof = OpenVisualizeDepthOfField(shaders, out.visualizeDepthOfField);
        !visualizeDof) {
        return visualizeDof;
    }

    if (auto scopes = OpenColorScopes(allocator, shaders, out.visualizeColorGrading); !scopes) {
        return scopes;
    }

    if (auto visualizeMotion = OpenVisualizeMotion(shaders, out.visualizeMotion);
        !visualizeMotion) {
        return visualizeMotion;
    }

    if (auto smaa = OpenSmaa(shaders, out.smaa); !smaa) {
        return smaa;
    }

    out.canvasRequest = canvasDisplay.Value();
    out.canvasRequest.state.drawConstantBytes = sizeof(PostCanvasTextConstants);
    out.canvasInputSlot = canvasInput.Value();
    out.canvasFontSlot = canvasFont.Value();
    out.canvasLinesSlot = canvasLines.Value();
    out.canvasCharsSlot = canvasChars.Value();

    uint32 temporalEntry = 0;
    auto temporal =
        OpenCompute(shaders, cache, PostTemporalAAUpsampleComputeType, PostTemporalTargetName,
                    sizeof(PostTemporalAAConstants), temporalEntry);
    if (!temporal) {
        return Result<void>::Failure(temporal.Error());
    }

    uint32 temporalMainEntry = 0;
    auto temporalMain =
        OpenCompute(shaders, cache, PostTemporalAAMainComputeType, PostTemporalTargetName,
                    sizeof(PostTemporalAAConstants), temporalMainEntry);
    if (!temporalMain) {
        return Result<void>::Failure(temporalMain.Error());
    }

    uint32 temporalLightShaftEntry = 0;
    auto temporalLightShaft =
        OpenCompute(shaders, cache, PostTemporalAALightShaftComputeType, PostTemporalTargetName,
                    sizeof(PostTemporalAAConstants), temporalLightShaftEntry);
    if (!temporalLightShaft) {
        return Result<void>::Failure(temporalLightShaft.Error());
    }

    uint32 composeEntry = 0;
    auto compose =
        OpenCompute(shaders, cache, PostTranslucencyComposeComputeType, PostComposeTargetName,
                    sizeof(PostTranslucencyComposeConstants), composeEntry);
    if (!compose) {
        return Result<void>::Failure(compose.Error());
    }

    auto composeScene =
        FindSlot(shaders, composeEntry, PostComposeSceneColorName, "PostTranslucencyCompose");
    auto composeColor =
        FindSlot(shaders, composeEntry, PostComposeTranslucencyName, "PostTranslucencyCompose");
    if (!composeScene || !composeColor) {
        return Result<void>::Failure(!composeScene ? composeScene.Error() : composeColor.Error());
    }

    auto histogramScene = FindSlot(shaders, histogramEntry, PostSceneColorName, "PostHistogram");
    auto histogramDebugScene =
        FindSlot(shaders, histogramDebugEntry, PostSceneColorName, "PostHistogram");
    auto histogramDebugMask =
        FindSlot(shaders, histogramDebugEntry, ExposureMeterMaskName, "PostHistogram");
    auto eyeHistogram = FindSlot(shaders, eyeEntry, EyeAdaptationHistogramName, "EyeAdaptation");
    auto eyePrevious = FindSlot(shaders, eyeEntry, EyeAdaptationPreviousName, "EyeAdaptation");
    auto readbackExposure =
        FindSlot(shaders, readbackEntry, PostExposureName, "PostExposureReadback");
    auto basicColor =
        FindSlot(shaders, basicEntry, BasicEyeAdaptationColorName, "BasicEyeAdaptation");
    auto basicPrevious =
        FindSlot(shaders, basicEntry, EyeAdaptationPreviousName, "BasicEyeAdaptation");
    auto basicCurve = FindSlot(shaders, basicEntry, ExposureCurveLutName, "BasicEyeAdaptation");
    auto basicMask = FindSlot(shaders, basicEntry, ExposureMeterMaskName, "BasicEyeAdaptation");
    auto eyeCurve = FindSlot(shaders, eyeEntry, ExposureCurveLutName, "EyeAdaptation");
    auto histogramMask = FindSlot(shaders, histogramEntry, ExposureMeterMaskName, "PostHistogram");
    auto readbackLocal =
        FindSlot(shaders, readbackEntry, AverageLocalExposureName, "PostExposureReadback");
    auto gridScene = FindSlot(shaders, gridEntry, PostSceneColorName, "LocalExposureGrid");
    auto logScene = FindSlot(shaders, logEntry, PostSceneColorName, "LocalExposureLogLuminance");
    auto eyeBlock = FindBlock(shaders, eyeEntry, LocalExposureBlockName, "EyeAdaptation");
    auto basicBlock = FindBlock(shaders, basicEntry, LocalExposureBlockName, "BasicEyeAdaptation");
    auto tonemapScene = FindSlot(shaders, tonemap.Value(), PostSceneColorName, "PostTonemap");
    auto tonemapExposure = FindSlot(shaders, tonemap.Value(), PostExposureName, "PostTonemap");
    auto tonemapLut = FindSlot(shaders, tonemap.Value(), PostCombinedLutName, "PostTonemap");
    auto tonemapBloom = FindSlot(shaders, tonemap.Value(), PostBloomName, "PostTonemap");
    auto tonemapBloomApply = FindSlot(shaders, tonemap.Value(), PostBloomApplyName, "PostTonemap");
    auto tonemapGrid = FindSlot(shaders, tonemap.Value(), LocalExposureGridName, "PostTonemap");
    auto tonemapBlurred =
        FindSlot(shaders, tonemap.Value(), BlurredLogLuminanceName, "PostTonemap");
    auto tonemapBlock = FindBlock(shaders, tonemap.Value(), LocalExposureBlockName, "PostTonemap");
    auto bloomGrid = FindSlot(shaders, downsampleEntry, LocalExposureGridName, "BloomDownsample");
    auto bloomBlurred =
        FindSlot(shaders, downsampleEntry, BlurredLogLuminanceName, "BloomDownsample");
    auto bloomBlock =
        FindBlock(shaders, downsampleEntry, LocalExposureBlockName, "BloomDownsample");
    auto bloomInput = FindSlot(shaders, downsampleEntry, BloomInputName, "BloomDownsample");
    auto bloomExposure = FindSlot(shaders, downsampleEntry, PostExposureName, "BloomDownsample");
    auto bloomFilter = FindSlot(shaders, blurEntry, BloomFilterName, "BloomBlur");
    auto bloomAdditive = FindSlot(shaders, blurEntry, BloomAdditiveName, "BloomBlur");
    auto fxaaInput = FindSlot(shaders, fxaaEntry.Value(), PostLdrColorName, "PostFxaa");
    auto upscaleInput = FindSlot(shaders, upscaleEntry.Value(), PostLdrColorName, "PostUpscale");
    auto temporalScene = FindSlot(shaders, temporalEntry, PostSceneColorName, "PostTemporalAA");
    auto temporalDepth = FindSlot(shaders, temporalEntry, PostSceneDepthName, "PostTemporalAA");
    auto temporalVelocity =
        FindSlot(shaders, temporalEntry, PostSceneVelocityName, "PostTemporalAA");
    auto temporalHistory = FindSlot(shaders, temporalEntry, PostHistoryName, "PostTemporalAA");
    auto temporalExposure = FindSlot(shaders, temporalEntry, PostExposureName, "PostTemporalAA");
    auto temporalStencil = FindSlot(shaders, temporalEntry, PostSceneStencilName, "PostTemporalAA");
    auto mainStencil =
        FindSlot(shaders, temporalMainEntry, PostSceneStencilName, "PostTemporalAAMain");
    auto mainScene = FindSlot(shaders, temporalMainEntry, PostSceneColorName, "PostTemporalAAMain");
    auto mainDepth = FindSlot(shaders, temporalMainEntry, PostSceneDepthName, "PostTemporalAAMain");
    auto mainVelocity =
        FindSlot(shaders, temporalMainEntry, PostSceneVelocityName, "PostTemporalAAMain");
    auto mainHistory = FindSlot(shaders, temporalMainEntry, PostHistoryName, "PostTemporalAAMain");
    auto mainExposure =
        FindSlot(shaders, temporalMainEntry, PostExposureName, "PostTemporalAAMain");
    auto shaftScene =
        FindSlot(shaders, temporalLightShaftEntry, PostSceneColorName, "PostTemporalAALightShaft");
    auto shaftDepth =
        FindSlot(shaders, temporalLightShaftEntry, PostSceneDepthName, "PostTemporalAALightShaft");
    auto shaftHistory =
        FindSlot(shaders, temporalLightShaftEntry, PostHistoryName, "PostTemporalAALightShaft");
    auto fusionScene =
        FindSlot(shaders, fusionSetupEntry, PostSceneColorName, "LocalExposureFusionSetup");
    auto fusionExposure =
        FindSlot(shaders, fusionSetupEntry, PostExposureName, "LocalExposureFusionSetup");
    auto fusionExposures =
        FindSlot(shaders, fusionBlendEntry, FusionExposuresName, "LocalExposureFusionBlend");
    auto fusionWeights =
        FindSlot(shaders, fusionBlendEntry, FusionWeightsName, "LocalExposureFusionBlend");
    auto fusionCoarser =
        FindSlot(shaders, fusionBlendEntry, FusionCoarserExposuresName, "LocalExposureFusionBlend");
    auto fusionPrevious =
        FindSlot(shaders, fusionBlendEntry, FusionPrevResultName, "LocalExposureFusionBlend");
    auto tonemapFusion = FindSlot(shaders, tonemap.Value(), ExposureFusionName, "PostTonemap");
    for (uint32 index = 0; index < PostLensTextureCount; ++index) {
        auto slot = FindSlot(shaders, tonemap.Value(), PostLensTextureNames[index], "PostTonemap");
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        out.tonemapLensTextureSlots[index] = slot.Value();
    }

    auto lensBlock = FindBlock(shaders, tonemap.Value(), PostLensBlockName, "PostTonemap");
    if (!lensBlock) {
        return Result<void>::Failure(lensBlock.Error());
    }

    out.tonemapLensSlot = lensBlock.Value();
    const Result<uint32>* fusionSlots[] = {&fusionScene,   &fusionExposure, &fusionExposures,
                                           &fusionWeights, &fusionCoarser,  &fusionPrevious,
                                           &tonemapFusion};
    for (const Result<uint32>* slot : fusionSlots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    const Result<uint32>* slots[] = {
        &histogramDebugScene, &histogramDebugMask, &readbackExposure,  &histogramScene,
        &eyeHistogram,        &eyePrevious,        &tonemapScene,      &tonemapExposure,
        &tonemapLut,          &tonemapBloom,       &tonemapBloomApply, &bloomInput,
        &bloomExposure,       &bloomFilter,        &bloomAdditive,     &fxaaInput,
        &upscaleInput,        &temporalScene,      &temporalDepth,     &temporalVelocity,
        &temporalHistory,     &temporalExposure,   &mainScene,         &mainDepth,
        &mainVelocity,        &mainHistory,        &mainExposure,      &shaftScene,
        &shaftDepth,          &shaftHistory,       &basicColor,        &basicPrevious,
        &basicCurve,          &basicMask,          &eyeCurve,          &histogramMask,
        &readbackLocal,       &gridScene,          &logScene,          &eyeBlock,
        &basicBlock,          &tonemapGrid,        &tonemapBlurred,    &tonemapBlock,
        &bloomGrid,           &bloomBlurred,       &bloomBlock,        &temporalStencil,
        &mainStencil};
    for (const Result<uint32>* slot : slots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    out.histogram = histogram.Value();
    out.histogramDebug = histogramDebug.Value();
    out.histogramDebugSceneColorSlot = histogramDebugScene.Value();
    out.histogramDebugMaskSlot = histogramDebugMask.Value();
    out.eyeAdaptation = eye.Value();
    out.exposureReadback = readback.Value();
    out.exposureReadbackExposureSlot = readbackExposure.Value();
    out.basicEyeAdaptation = basic.Value();
    out.basicColorSlot = basicColor.Value();
    out.basicPreviousSlot = basicPrevious.Value();
    out.basicCurveSlot = basicCurve.Value();
    out.basicMaskSlot = basicMask.Value();
    out.eyeCurveSlot = eyeCurve.Value();
    out.histogramMaskSlot = histogramMask.Value();
    out.exposureReadbackLocalSlot = readbackLocal.Value();
    out.localExposureGrid = grid.Value();
    out.localExposureLogLuminance = logLuminance.Value();
    out.localExposureGridSceneSlot = gridScene.Value();
    out.localExposureLogSceneSlot = logScene.Value();
    out.eyeLocalExposureSlot = eyeBlock.Value();
    out.basicLocalExposureSlot = basicBlock.Value();
    out.tonemapGridSlot = tonemapGrid.Value();
    out.tonemapBlurredSlot = tonemapBlurred.Value();
    out.tonemapLocalExposureSlot = tonemapBlock.Value();
    out.bloomGridSlot = bloomGrid.Value();
    out.bloomBlurredSlot = bloomBlurred.Value();
    out.bloomLocalExposureSlot = bloomBlock.Value();
    out.fusionSetup = fusionSetup.Value();
    out.fusionSetupSceneSlot = fusionScene.Value();
    out.fusionSetupExposureSlot = fusionExposure.Value();
    out.fusionBlend = fusionBlend.Value();
    out.fusionBlendExposuresSlot = fusionExposures.Value();
    out.fusionBlendWeightsSlot = fusionWeights.Value();
    out.fusionBlendCoarserSlot = fusionCoarser.Value();
    out.fusionBlendPreviousSlot = fusionPrevious.Value();
    out.tonemapFusionSlot = tonemapFusion.Value();
    out.color = Move(color);
    out.bloomDownsample = downsample.Value();
    out.bloomBlur = blur.Value();
    out.tonemapRequest = request.Value();
    out.tonemapRequest.state.drawConstantBytes = sizeof(PostTonemapConstants);
    out.fxaaRequest = fxaaDisplay.Value();
    out.fxaaRequest.state.drawConstantBytes = sizeof(PostFxaaConstants);
    out.upscaleRequest = upscaleDisplay.Value();
    out.upscaleRequest.state.drawConstantBytes = sizeof(PostUpscaleConstants);
    out.fxaaInputSlot = fxaaInput.Value();
    out.upscaleInputSlot = upscaleInput.Value();
    out.histogramSceneColorSlot = histogramScene.Value();
    out.eyeHistogramSlot = eyeHistogram.Value();
    out.eyePreviousSlot = eyePrevious.Value();
    out.tonemapSceneColorSlot = tonemapScene.Value();
    out.tonemapExposureSlot = tonemapExposure.Value();
    out.tonemapLutSlot = tonemapLut.Value();
    out.tonemapBloomSlot = tonemapBloom.Value();
    out.tonemapBloomApplySlot = tonemapBloomApply.Value();
    out.bloomInputSlot = bloomInput.Value();
    out.bloomExposureSlot = bloomExposure.Value();
    out.bloomFilterSlot = bloomFilter.Value();
    out.bloomAdditiveSlot = bloomAdditive.Value();
    out.temporal.pipeline = temporal.Value();
    out.temporal.sceneColorSlot = temporalScene.Value();
    out.temporal.depthSlot = temporalDepth.Value();
    out.temporal.velocitySlot = temporalVelocity.Value();
    out.temporal.historySlot = temporalHistory.Value();
    out.temporal.exposureSlot = temporalExposure.Value();
    out.temporal.stencilSlot = temporalStencil.Value();
    out.temporalMain.pipeline = temporalMain.Value();
    out.temporalMain.sceneColorSlot = mainScene.Value();
    out.temporalMain.depthSlot = mainDepth.Value();
    out.temporalMain.velocitySlot = mainVelocity.Value();
    out.temporalMain.historySlot = mainHistory.Value();
    out.temporalMain.exposureSlot = mainExposure.Value();
    out.temporalMain.stencilSlot = mainStencil.Value();
    out.temporalLightShaft.pipeline = temporalLightShaft.Value();
    out.temporalLightShaft.sceneColorSlot = shaftScene.Value();
    out.temporalLightShaft.depthSlot = shaftDepth.Value();
    out.temporalLightShaft.historySlot = shaftHistory.Value();
    out.translucencyCompose = compose.Value();
    out.translucencyComposeSceneSlot = composeScene.Value();
    out.translucencyComposeColorSlot = composeColor.Value();
    out.ready = true;
    return Result<void>::Success();
}

IntVec2 PostChainScreenSize(const PostChainInputs& inputs) noexcept {
    const bool native = inputs.outputSize.x == 0 && inputs.outputSize.y == 0;
    if (native || inputs.settings == nullptr) {
        return inputs.renderSize;
    }

    // 외부 어댑터는 늘 출력 크기다(50.5절 UP1 — 고른 뒤 내장으로 돌아가도 jitter와 판이 맞게
    // UsesTemporalUpsampling).
    const bool upsampling = TemporalOutputAtOutputSize(
        IsTemporalAntiAliasing(inputs.settings->antiAliasing),
        UsesTemporalUpsampling(*inputs.settings), inputs.temporalAdapter != nullptr);
    return upsampling ? inputs.outputSize : inputs.renderSize;
}

Result<PostChainOutputs> AddPostChainPasses(RenderGraph& graph, PipelineCache& cache,
                                            const PostChainShaders& opened,
                                            const PostChainInputs& inputs) noexcept {
    if (!opened.ready) {
        return Result<PostChainOutputs>::Failure(ErrorCode::NotReady);
    }

    if (inputs.settings == nullptr || inputs.sceneColor.IsNull() || inputs.renderSize.x <= 0 ||
        inputs.renderSize.y <= 0 || inputs.sceneColorExtent.x <= 0 ||
        inputs.sceneColorExtent.y <= 0 ||
        (inputs.swapChain.IsNull() && inputs.outputTexture.IsNull()) ||
        !(inputs.preExposure > 0.0f)) {
        Log::Error(LogRenderer, "Renderer post chain inputs are incomplete (settings, scene color, "
                                "size, output or pre-exposure); the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const bool native = inputs.outputSize.x == 0 && inputs.outputSize.y == 0;
    const IntVec2 outputSize = native ? inputs.renderSize : inputs.outputSize;
    if (!IsViewResolutionValid(inputs.renderSize, outputSize) || inputs.outputRectMin.x < 0 ||
        inputs.outputRectMin.y < 0) {
        Log::Error(LogRenderer,
                   "Renderer post chain output rectangle is invalid (render {RenderX}x{RenderY}, "
                   "output {OutputX}x{OutputY}); the view is not displayed",
                   inputs.renderSize.x, inputs.renderSize.y, outputSize.x, outputSize.y);
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const PostSettings& settings = *inputs.settings;
    if (settings.antiAliasing != AntiAliasingMethod::None &&
        settings.antiAliasing != AntiAliasingMethod::Fxaa &&
        !IsTemporalAntiAliasing(settings.antiAliasing) &&
        settings.antiAliasing != AntiAliasingMethod::Smaa) {
        Log::Error(LogRenderer,
                   "Renderer post chain anti-aliasing method {Method} is unknown; the view is not "
                   "displayed",
                   static_cast<int32>(settings.antiAliasing));
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (static_cast<uint32>(settings.exposureMethod) >
        static_cast<uint32>(LastAutoExposureMethod)) {
        Log::Error(LogRenderer,
                   "Renderer post chain auto exposure method {Method} is unknown; the view is not "
                   "displayed",
                   static_cast<int32>(settings.exposureMethod));
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (static_cast<uint32>(settings.localExposureMethod) >
        static_cast<uint32>(LastLocalExposureMethod)) {
        Log::Error(LogRenderer,
                   "Renderer post chain local exposure method {Method} is unknown; the view is not "
                   "displayed",
                   static_cast<int32>(settings.localExposureMethod));
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.depthOfFieldVisualization != nullptr && inputs.sceneDepth.IsNull()) {
        Log::Error(LogRenderer, "Renderer post chain depth of field visualization has no scene "
                                "depth; the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.motionVisualization != nullptr && inputs.motionVisualization->depth.IsNull()) {
        Log::Error(LogRenderer, "Renderer post chain motion visualization has no scene depth; the "
                                "view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    // 별도 반투명은 그것을 합성하는 어댑터만 받는다. 다른 방식에 주면 화면에서 사라진다.
    if (!inputs.separateTranslucency.IsNull() &&
        (inputs.temporalAdapter == nullptr || !IsTemporalAntiAliasing(settings.antiAliasing))) {
        Log::Error(LogRenderer,
                   "Renderer post chain got separate translucency for a view without a temporal "
                   "upscaler that composes it; the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    // 왜곡하는 업스케일러가 없는데 왜곡을 맡기면 화면이 곧게 남는다.
    if (!inputs.lensDistortionLut.IsNull() &&
        (inputs.temporalAdapter == nullptr || inputs.lensDistortionShaders == nullptr ||
         inputs.engineShaders == nullptr || !IsTemporalAntiAliasing(settings.antiAliasing))) {
        Log::Error(LogRenderer,
                   "Renderer post chain got a lens distortion for a view without a temporal "
                   "upscaler that applies it; the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.visualizeSuperResolution &&
        (inputs.temporalAdapter == nullptr ||
         inputs.temporalAdapter->Method() != TemporalUpscalerMethod::SuperResolution ||
         !IsTemporalAntiAliasing(settings.antiAliasing))) {
        Log::Error(LogRenderer,
                   "Renderer post chain got a super resolution visualization for a view that does "
                   "not use super resolution; the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    // 처리 해상도는 1/2·1/4·1/8, 축소 품질 둘은 Bilinear·High뿐이다(51.4.6절 PP1f3 — 설정 범위가
    // 막지만 사슬을 바로 쓰는 쪽도 막는다; 범위 밖 지수는 사슬 단 번호를 넘친다).
    const auto downsampleQualityValid = [](BloomDownsampleMode mode) noexcept {
        return mode == BloomDownsampleMode::Bilinear || mode == BloomDownsampleMode::High;
    };
    if (static_cast<uint32>(inputs.processingResolution) > LastPostProcessingResolution ||
        !downsampleQualityValid(inputs.downsampleQuality) ||
        !downsampleQualityValid(inputs.downsampleChainQuality)) {
        Log::Error(LogRenderer,
                   "Renderer post chain processing resolution {Resolution} or downsample quality "
                   "{Quality}/{ChainQuality} is unknown; the view is not displayed",
                   static_cast<int32>(inputs.processingResolution),
                   static_cast<int32>(inputs.downsampleQuality),
                   static_cast<int32>(inputs.downsampleChainQuality));
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    // 노출 선택에 직전 평균 장면 휘도를 더한다(51.4.6절 PP1f2 — LUT 끔 CPU 커브, UE
    // GetLastAverageSceneLuminance).
    EyeAdaptationOptions eyeOptions = inputs.eyeAdaptation;
    eyeOptions.lastAverageSceneLuminance = static_cast<double>(inputs.lastAverageSceneLuminance);
    const EyeAdaptationParameters parameters = ComputeEyeAdaptationParameters(settings, eyeOptions);
    const float oneOverPreExposure = 1.0f / inputs.preExposure;
    PostChainOutputs outputs;
    // TAA(29.9절 RS6d — UE PostProcessing.cpp:1107–1184 자리): 새 history가 그 뒤 사슬의 장면
    // 색(원점 사각형)이다. MainUpsampling은 출력 크기라 뒤에 spatial upscale이 없고, Main은 render
    // 크기라 render ≠ 출력이면 tone map·FXAA 뒤 spatial upscale이 붙는다.
    PostChainInputs chain = inputs;
    if (IsTemporalAntiAliasing(settings.antiAliasing)) {
        const bool upsampling = TemporalOutputAtOutputSize(true, UsesTemporalUpsampling(settings),
                                                           inputs.temporalAdapter != nullptr);
        const IntVec2 temporalSize = PostChainScreenSize(inputs);
        TemporalUpscaler builtin(upsampling ? opened.temporal : opened.temporalMain, upsampling);
        Upscaler& upscaler = inputs.temporalAdapter != nullptr
                                 ? static_cast<Upscaler&>(*inputs.temporalAdapter)
                                 : static_cast<Upscaler&>(builtin);
        UpscaleInputs temporal;
        temporal.color = inputs.sceneColor;
        temporal.colorRectMin = inputs.viewRectMin;
        temporal.colorExtent = inputs.sceneColorExtent;
        temporal.renderSize = inputs.renderSize;
        temporal.outputSize = temporalSize;
        temporal.depth = inputs.temporal.depth;
        temporal.motion = inputs.temporal.velocity;
        temporal.stencil = inputs.temporal.stencil;
        temporal.exposure = inputs.temporal.exposure;
        temporal.history = inputs.temporal.history;
        temporal.historySize = inputs.temporal.historySize;
        temporal.historyPreExposure = inputs.temporal.historyPreExposure;
        temporal.preExposure = inputs.preExposure;
        temporal.clipToPrevClip = inputs.temporal.clipToPrevClip;
        temporal.jitter = inputs.temporal.jitter;
        temporal.resetHistory = inputs.temporal.reset;
        temporal.frameIndex = inputs.frameIndex;
        temporal.propagateAlpha = settings.propagateAlpha;
        temporal.scene = inputs.scene;
        temporal.view = inputs.view;
        temporal.deltaTime = inputs.deltaTime;
        temporal.engineShaders = inputs.engineShaders;
        temporal.nearPlane = inputs.nearPlane;
        temporal.tanHalfFov = inputs.tanHalfFov;
        temporal.sharpness = inputs.upscalerSharpness;
        temporal.dlssModel = inputs.dlssModel;
        temporal.preTranslucencyColor = inputs.preTranslucencyColor;
        temporal.separateTranslucency = inputs.separateTranslucency;
        temporal.passthroughTranslucencyAlpha = inputs.passthroughTranslucencyAlpha;
        temporal.superResolution = settings.superResolution;
        if (!inputs.lensDistortionLut.IsNull()) {
            temporal.lensDistortion = inputs.lensDistortion;
            temporal.lensDistortionLut = inputs.lensDistortionLut;
        }

        temporal.lensDistortionShaders = inputs.lensDistortionShaders;
        temporal.rotationalClipToPrevClip = inputs.temporal.rotationalClipToPrevClip;
        temporal.viewToClip = inputs.temporal.viewToClip;
        temporal.gbufferB = inputs.temporal.gbufferB;
        temporal.cameraLocation = inputs.temporal.cameraLocation;
        temporal.translatedWorldToClip = inputs.temporal.translatedWorldToClip;
        temporal.clipToTranslatedWorld = inputs.temporal.clipToTranslatedWorld;
        if (inputs.temporalAdapter != nullptr) {
            // 어댑터 history는 어댑터 소유다(50.2절 D8).
            temporal.history = GraphTexture{};
            temporal.historySize = IntVec2(0, 0);
        }

        temporal.visualization =
            inputs.visualizeSuperResolution ? &outputs.visualizeSuperResolutionPixels : nullptr;
        auto history = upscaler.AddPasses(graph, cache, temporal);
        if (!history) {
            return Result<PostChainOutputs>::Failure(history.Error());
        }

        outputs.temporalHistory = history.Value();
        outputs.temporalHistorySize = temporalSize;
        chain.sceneColor = outputs.visualizeSuperResolutionPixels.IsNull()
                               ? history.Value()
                               : outputs.visualizeSuperResolutionPixels;
        chain.sceneColorExtent = temporalSize;
        chain.viewRectMin = IntVec2(0, 0);
        chain.renderSize = temporalSize;
    }

    // 후처리 머티리얼(51.9.6절 PP6c)이다. gamma만 사슬은 하나도 그리지 않는다. 노출 pass 앞의
    // 자리는 이전 프레임 노출을 읽는다.
    PostMaterialSource* const materials = inputs.gammaOnly ? nullptr : inputs.materials;
    const auto hasMaterials = [materials](material::BlendableLocation location) noexcept {
        return materials != nullptr && materials->Has(location);
    };
    const auto sceneColorImage = [&chain]() noexcept {
        return PostMaterialImage{
            chain.sceneColor,
            PostMaterialRect{chain.viewRectMin, chain.renderSize, chain.sceneColorExtent}};
    };
    const GraphTexture earlierExposure =
        inputs.previousExposure.IsNull() ? inputs.temporal.exposure : inputs.previousExposure;
    // 다음 프레임 SSR이 추적하는 색이다. 이번 사슬의 장면 색은 그대로다(UE PostProcessing.cpp
    // BL_SSRInput).
    if (hasMaterials(material::BlendableLocation::ScreenSpaceReflectionInput)) {
        PostMaterialStage stage;
        stage.location = material::BlendableLocation::ScreenSpaceReflectionInput;
        stage.inputs[0] = sceneColorImage();
        stage.exposure = earlierExposure;
        stage.format = PostBloomFormat;
        auto drawn = materials->AddPasses(stage);
        if (!drawn) {
            return Result<PostChainOutputs>::Failure(drawn.Error());
        }

        if (drawn.Value().drawn) {
            outputs.screenSpaceReflectionInput = drawn.Value().image.texture;
            outputs.screenSpaceReflectionInputRect = drawn.Value().image.rect;
        }
    }

    // motion blur(51.6.7절 PP3c — UE PostProcessing.cpp:1190–1273 자리): TAA history를 덮지 않게 새
    // 텍스처에 쓰고 뒤 사슬은 그것을 읽는다.
    if (inputs.motionBlur != nullptr) {
        auto blurred = AddChainMotionBlur(graph, cache, inputs, chain);
        if (!blurred) {
            return Result<PostChainOutputs>::Failure(blurred.Error());
        }

        outputs.motionBlurred = blurred.Value();
        chain.sceneColor = blurred.Value();
        chain.sceneColorExtent = chain.renderSize;
        chain.viewRectMin = IntVec2(0, 0);
    }

    // AfterMotionBlur 합성(28.4.2절 RS5c3 — UE motion blur 자리, PostProcessing.cpp:1275–1290)이다.
    if (!inputs.afterMotionBlurTranslucency.IsNull()) {
        if (!IsTemporalAntiAliasing(settings.antiAliasing) && inputs.motionBlur == nullptr) {
            // 렌더러는 TAA도 motion blur도 없는 view의 AfterMotionBlur를 AfterDOF 합성 뒤에
            // 합성한다(호출 계약 위반).
            Log::Error(LogRenderer,
                       "Renderer post chain got After Motion Blur translucency for a view "
                       "without temporal AA or motion blur; the view is not displayed");
            return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
        }

        PostMaterialImage translucency{
            inputs.afterMotionBlurTranslucency,
            PostMaterialRect{inputs.viewRectMin, inputs.renderSize, inputs.sceneColorExtent}};
        if (!inputs.lensDistortionLut.IsNull()) {
            // 화면 밖은 색 0, 투과 1이다.
            LensWarpInputs warp;
            warp.color = translucency.texture;
            warp.extent = translucency.rect.extent;
            warp.rectMin = translucency.rect.min;
            warp.rectSize = translucency.rect.size;
            warp.lut = inputs.lensDistortionLut;
            warp.lutSize = inputs.lensDistortion.lutSize;
            auto warped = AddLensWarpPass(graph, cache, *inputs.engineShaders,
                                          *inputs.lensDistortionShaders, warp);
            if (!warped) {
                return Result<PostChainOutputs>::Failure(warped.Error());
            }

            translucency.texture = warped.Value();
            translucency.rect =
                PostMaterialRect{IntVec2(0, 0), inputs.renderSize, inputs.renderSize};
        }

        auto composed = AddChainTranslucencyCompose(graph, opened, inputs, translucency, chain);
        if (!composed) {
            return Result<PostChainOutputs>::Failure(composed.Error());
        }

        outputs.translucencyComposed = composed.Value();
        chain.sceneColor = composed.Value();
    }

    if (hasMaterials(material::BlendableLocation::SceneColorBeforeBloom)) {
        PostMaterialStage stage;
        stage.location = material::BlendableLocation::SceneColorBeforeBloom;
        stage.inputs[0] = sceneColorImage();
        stage.exposure = earlierExposure;
        stage.format = PostBloomFormat;
        auto drawn = materials->AddPasses(stage);
        if (!drawn) {
            return Result<PostChainOutputs>::Failure(drawn.Error());
        }

        chain.sceneColor = drawn.Value().image.texture;
    }

    // half-res 장면 색과 장면 축소 사슬(PC5a — 51.4.2절 PP1b1, UE PostProcessing.cpp:1318–1427):
    // histogram·bloom·지역 노출(51.4.3절 PP1c1 — 수동 노출에서도)이 있을 때만 만든다. 노출 전이라
    // threshold 없는 축소는 빈 노출을 묶는다.
    // 처리 해상도(51.4.6절 PP1f3 — UE r.PostProcessing.QuarterResolutionDownsample): histogram·
    // 지역 노출 grid·장면 사슬·bloom 사슬의 입력은 view 크기 ÷ 2^지수다.
    const uint32 processingExponent = PostProcessingResolutionExponent(chain.processingResolution);
    // super resolution 가시화는 색으로 값을 읽으므로 빛 번짐을 더하지 않는다(54.9절).
    const bool bloomAllowed = !chain.visualizeSuperResolution;
    // convolution bloom(51.8.11절 PP5c)이다. 셰이더가 없으면 Standard로 그린다.
    const PostConvolutionBloomInputs* const convolution =
        bloomAllowed && !chain.gammaOnly && chain.convolutionBloom != nullptr &&
                chain.convolutionBloom->shaders != nullptr &&
                chain.convolutionBloom->shaders->IsOpen() &&
                chain.convolutionBloom->shaderSet != nullptr && ConvolutionBloomEnabled(settings)
            ? chain.convolutionBloom
            : nullptr;
    const bool standardBloom = settings.bloomMethod == BloomMethod::Standard ||
                               (convolution == nullptr && ConvolutionBloomEnabled(settings));
    BloomPlan bloomPlan;
    const bool bloomPlanned =
        bloomAllowed && standardBloom &&
        PlanBloom(chain.viewRectMin, chain.renderSize, settings, bloomPlan, processingExponent);
    const IntVec2 halfSize = PostHalfResolutionSize(chain.viewRectMin, chain.renderSize);
    const IntVec2 processingSize =
        PostDownscaledSize(chain.viewRectMin, chain.renderSize, processingExponent);
    IntVec2 chainSizes[PostSceneChainStageCount];
    PostSceneChainSizes(chain.viewRectMin, chain.renderSize, chainSizes, processingExponent);
    const uint32 blurredStage = LocalExposureBlurredStageFor(processingExponent);
    // 지역 노출(51.4.3절 PP1c1): Bilateral이고 켜져 있으면 grid, blend > 0이면 blurred 휘도도
    // 만든다(UE :1367, :870 bLocalExposureBlurredLum).
    // 지역 노출 가시화(51.4.5절 PP1e2 — UE :800)는 지역 노출을 설정과 상관없이 켠다. gamma만 사슬은
    // 가시화하지 않는다(UE 최소 후처리 :1719).
    const bool visualize = chain.visualizeLocalExposure && !chain.gammaOnly;
    // HDR 가시화(51.4.5절 PP1e3 — UE :492·:793): gamma만 사슬도 가시화하고, 켜지면 노출 방식과
    // 상관없이 histogram을 만든다(축소해 가시화만 읽는다).
    const bool visualizeHdr = chain.visualizeHdr;
    const bool histogramPass = (!parameters.manual && !parameters.basic) || visualizeHdr;
    const LocalExposureParameters local = ComputeLocalExposureParameters(
        settings, parameters, processingSize, static_cast<double>(chain.lastAverageSceneLuminance),
        visualize);
    const bool blurredLuminance = local.enabled && local.blurredLuminanceBlend > 0.0;
    // bloom setup에 지역 노출을 곱하는가(51.4.3절 PP1c2 — UE r.Bloom.ApplyLocalExposure)와 setup
    // pass를 거는가다(threshold가 있거나 지역 노출을 곱하면 — UE :1522–1527).
    const bool localBloom = chain.applyLocalExposureToBloom && local.enabled;
    // lens flare(51.7.4절 PP4b)는 bloom이 쓰는 사슬을 읽고, bloom 단이 모두 꺼져도 그린다.
    const bool lensFlares = bloomAllowed && !chain.gammaOnly && chain.lens != nullptr &&
                            chain.lens->shaders != nullptr && chain.lens->shaders->IsOpen() &&
                            LensFlareEnabled(settings, chain.lens->settings);
    const bool bloomChainNeeded = bloomPlanned || lensFlares;
    const bool bloomThreshold = settings.bloomThreshold > PostBloomThresholdOff;
    // convolution bloom의 lens flare는 setup을 거치지 않은 장면 사슬을 읽는다(UE).
    const bool bloomSetupPass =
        bloomChainNeeded && convolution == nullptr && (bloomThreshold || localBloom);
    // convolution bloom이 읽는 축소 단(0이면 처리 전 장면 색)이다.
    const uint32 convolutionExponent =
        convolution != nullptr ? convolution->plan.sourceExponent : 0;
    // grid·blurred가 없는 pass가 묶는 빈 자리(51.4.3절 PP1c2 — 셰이더는 읽지 않는다)다.
    LocalExposureReads emptyLocal;
    {
        auto emptyGrid =
            AddEmptyTexture(graph, 1, LocalExposureGridFormat, "LocalExposureGridEmpty",
                            graphics::TextureDimension::Texture3D);
        if (!emptyGrid) {
            return Result<PostChainOutputs>::Failure(emptyGrid.Error());
        }

        auto emptyBlurred = AddEmptyTexture(graph, 1, PostBloomFormat, "LocalExposureBlurredEmpty");
        if (!emptyBlurred) {
            return Result<PostChainOutputs>::Failure(emptyBlurred.Error());
        }

        emptyLocal.grid = emptyGrid.Value();
        emptyLocal.blurred = emptyBlurred.Value();
    }

    GraphTexture noExposure{};
    if (!parameters.manual || bloomChainNeeded || local.enabled || visualizeHdr ||
        convolution != nullptr) {
        auto empty = AddEmptyTexture(graph, 1, PostExposureFormat, "PostExposureEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        noExposure = empty.Value();
        DownsampleStep step;
        step.input = chain.sceneColor;
        step.inputMin = chain.viewRectMin;
        step.inputSize = chain.renderSize;
        step.inputExtent = chain.sceneColorExtent;
        step.outputSize = halfSize;
        step.mode = chain.downsampleQuality;
        step.exposure = noExposure;
        step.local = emptyLocal;
        step.pass = &PostHalfResPassName;
        step.name = "PostHalfResSceneColor";
        auto half = AddDownsample(graph, opened, step, oneOverPreExposure);
        if (!half) {
            return Result<PostChainOutputs>::Failure(half.Error());
        }

        outputs.halfResSceneColor = half.Value();
        outputs.halfResSize = halfSize;
        // quarter·eighth(51.4.6절 PP1f3 — UE PostProcessing.cpp:1333–1352): 앞 해상도의 원점
        // 사각형을 같은 품질로 줄인다.
        GraphTexture processing = outputs.halfResSceneColor;
        IntVec2 processingInput = halfSize;
        outputs.processingSceneColor = processing;
        const uint32 lastExponent = math::Max(processingExponent, convolutionExponent);
        for (uint32 exponent = 2; exponent <= lastExponent; ++exponent) {
            const bool quarter = exponent == 2;
            DownsampleStep lower;
            lower.input = processing;
            lower.inputSize = processingInput;
            lower.inputExtent = processingInput;
            lower.outputSize = PostDownscaledSize(chain.viewRectMin, chain.renderSize, exponent);
            lower.mode = chain.downsampleQuality;
            lower.exposure = noExposure;
            lower.local = emptyLocal;
            lower.pass = quarter ? &PostQuarterResPassName : &PostEighthResPassName;
            lower.name = quarter ? "PostQuarterResSceneColor" : "PostEighthResSceneColor";
            auto lowered = AddDownsample(graph, opened, lower, oneOverPreExposure);
            if (!lowered) {
                return Result<PostChainOutputs>::Failure(lowered.Error());
            }

            processing = lowered.Value();
            processingInput = lower.outputSize;
            (quarter ? outputs.quarterResSceneColor : outputs.eighthResSceneColor) = processing;
            if (exponent == processingExponent) {
                outputs.processingSceneColor = processing;
            }
        }

        outputs.processingSize = processingSize;
    }

    // 장면 사슬의 소비자는 threshold 없는 bloom·lens flare, Basic 노출, 지역 노출 blurred 휘도다(UE
    // bProduceSceneColorChain). UE는 threshold가 있어도 Gaussian bloom이면 사슬을 만들지만 그때
    // bloom은 setup 사슬을 쓰므로(UE :1530–1561) 소비자가 없어 만들지 않는다(출력은 같다).
    // Basic이면 단 1이 알파에 log 휘도를 넣는다(UE bLogLumaInAlpha).
    if ((bloomChainNeeded && !bloomSetupPass) || parameters.basic || blurredLuminance) {
        outputs.sceneChain[0] = outputs.processingSceneColor;
        if (auto added = AddDownsampleChain(
                graph, opened, outputs.sceneChain, chainSizes, noExposure, emptyLocal,
                SceneDownsamplePassName, "SceneDownsample", oneOverPreExposure,
                chain.downsampleChainQuality, parameters.basic ? &parameters : nullptr);
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    }

    // 지역 노출 bilateral grid(51.4.3절 PP1c1 — UE AddLocalExposurePass, 입력 처리 해상도 장면 색 —
    // 51.4.6절 PP1f3).
    const shader::ShaderFloat4 exposureWeights = ExposureWeightsConstant(parameters);
    if (local.enabled) {
        auto grid = CreatePostTexture(
            graph, graphics::TextureDimension::Texture3D, static_cast<uint32>(local.gridTiles.x),
            static_cast<uint32>(local.gridTiles.y), LocalExposureGridDepth, LocalExposureGridFormat,
            "LocalExposureGrid");
        if (!grid) {
            return Result<PostChainOutputs>::Failure(grid.Error());
        }

        auto write = WriteView(graph, grid.Value());
        if (!write) {
            return Result<PostChainOutputs>::Failure(write.Error());
        }

        PostComputeDispatch<LocalExposureGridConstants> dispatch;
        dispatch.pipeline = opened.localExposureGrid;
        dispatch.readSlots[0] = opened.localExposureGridSceneSlot;
        dispatch.reads[0] = outputs.processingSceneColor;
        dispatch.readCount = 1;
        dispatch.target = write.Value();
        dispatch.groups = ComputeGroupCount{static_cast<uint32>(local.gridTiles.x),
                                            static_cast<uint32>(local.gridTiles.y), 1};
        dispatch.what = "local exposure grid";
        dispatch.constants.rect = {0, 0, processingSize.x, processingSize.y};
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.luminanceMin),
                                        oneOverPreExposure};
        dispatch.constants.weights = exposureWeights;
        GraphPassAccesses accesses(graph);
        accesses.Texture(outputs.processingSceneColor, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(LocalExposureGridPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        outputs.localExposureGrid = grid.Value();
        outputs.localExposureGridTiles = local.gridTiles;
    }

    // blurred log 휘도(51.4.3절 PP1c1 — UE AddLocalExposureBlurredLogLuminancePass): 장면 사슬 1/32
    // 단(처리 해상도 지수에 따라 4·3·2 — 51.4.6절 PP1f3)의 log 휘도에 Gaussian(tint 1, additive
    // 없음, mirror 주소)을 건다.
    if (blurredLuminance) {
        const IntVec2 size = chainSizes[blurredStage];
        GraphTexture logTexture{};
        auto logWrite = CreateBloomTexture(graph, size, "LocalExposureLogLuminance", logTexture);
        if (!logWrite) {
            return Result<PostChainOutputs>::Failure(logWrite.Error());
        }

        PostComputeDispatch<LocalExposureLogLuminanceConstants> dispatch;
        dispatch.pipeline = opened.localExposureLogLuminance;
        dispatch.readSlots[0] = opened.localExposureLogSceneSlot;
        dispatch.reads[0] = outputs.sceneChain[blurredStage];
        dispatch.readCount = 1;
        dispatch.target = logWrite.Value();
        dispatch.groups = GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                                        BloomGroupSide, BloomGroupSide);
        dispatch.what = "local exposure log luminance";
        dispatch.constants.size = {static_cast<uint32>(size.x), static_cast<uint32>(size.y), 0, 0};
        dispatch.constants.histogram = {0.0f, 0.0f, static_cast<float>(parameters.luminanceMin),
                                        oneOverPreExposure};
        dispatch.constants.weights = exposureWeights;
        GraphPassAccesses accesses(graph);
        accesses.Texture(dispatch.reads[0], graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(LocalExposureLogLuminancePassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        auto additiveEmpty =
            AddEmptyTexture(graph, 1, PostBloomFormat, "LocalExposureBlurAdditiveEmpty");
        if (!additiveEmpty) {
            return Result<PostChainOutputs>::Failure(additiveEmpty.Error());
        }

        GaussianBlurStep blur;
        blur.filter = logTexture;
        blur.size = size;
        blur.radius = BloomBlurRadius(
            size.x, static_cast<double>(settings.localExposureBlurredLuminanceKernelSizePercent));
        blur.empty = additiveEmpty.Value();
        blur.mirror = true;
        blur.pass = &LocalExposureBlurPassName;
        blur.nameX = "LocalExposureGaussianX";
        blur.nameY = "LocalExposureGaussianY";
        auto blurred = AddGaussianBlur(graph, opened, blur);
        if (!blurred) {
            return Result<PostChainOutputs>::Failure(blurred.Error());
        }

        outputs.blurredLogLuminance = blurred.Value();
        outputs.blurredLogLuminanceSize = size;
    }

    // 지역 노출 파라미터 상수 블록(51.4.3절 PP1c1 — 꺼져 있으면 모두 0)이다.
    LocalExposureConstants localBlock{};
    if (local.enabled) {
        localBlock.localExposureContrast = {static_cast<float>(local.highlightContrast),
                                            static_cast<float>(local.shadowContrast),
                                            static_cast<float>(local.detailStrength),
                                            static_cast<float>(local.blurredLuminanceBlend)};
        localBlock.localExposureMiddle = {static_cast<float>(local.middleGreyCompensation),
                                          static_cast<float>(local.gridUvScale[0]),
                                          static_cast<float>(local.gridUvScale[1]),
                                          LocalExposureBlockBilateral};
        localBlock.localExposureThreshold = {
            static_cast<float>(local.highlightThreshold), static_cast<float>(local.shadowThreshold),
            static_cast<float>(local.highlightThresholdRangeInverse),
            static_cast<float>(local.shadowThresholdRangeInverse)};
        localBlock.localExposureGrid = {static_cast<uint32>(local.gridTiles.x),
                                        static_cast<uint32>(local.gridTiles.y),
                                        static_cast<uint32>(outputs.blurredLogLuminanceSize.x),
                                        static_cast<uint32>(outputs.blurredLogLuminanceSize.y)};
        localBlock.localExposureHistogram = {static_cast<float>(parameters.histogramScale),
                                             static_cast<float>(parameters.histogramBias),
                                             static_cast<float>(parameters.luminanceMin), 0.0f};
        localBlock.localExposureWeights = exposureWeights;
    } else if (local.fusion) {
        // Fusion(51.4.4절 PP1d)은 tone map만 블록을 읽는다(휘도 하한·가중과 방식).
        localBlock.localExposureMiddle = {0.0f, 0.0f, 0.0f, LocalExposureBlockFusion};
        localBlock.localExposureHistogram = {static_cast<float>(parameters.histogramScale),
                                             static_cast<float>(parameters.histogramBias),
                                             static_cast<float>(parameters.luminanceMin), 0.0f};
        localBlock.localExposureWeights = exposureWeights;
    }

    // tone map·setup이 읽는 지역 노출 자리(51.4.3절 PP1c2 — 없으면 빈 자리)다.
    LocalExposureReads localReads = emptyLocal;
    if (local.enabled) {
        localReads.grid = outputs.localExposureGrid;
        if (!outputs.blurredLogLuminance.IsNull()) {
            localReads.blurred = outputs.blurredLogLuminance;
        }
    }

    // 미터링 mask와 보정 커브 LUT(51.4.2절 PP1b3)다. 없으면 빈 1×1을 묶는다(셰이더는 읽지 않는다).
    // 수동 노출은 histogram·Basic을 돌리지 않으므로 mask가 필요 없다(HDR 가시화가 histogram을
    // 강제하면 그 histogram은 mask를 읽는다 — 51.4.5절 PP1e3). 커브는 수동에도 곱한다(UE
    // IsCurveLUTUsed는 노출 방식을 보지 않는다 — 평균은 노출 CS가 읽은 histogram 값, 없으면 빈
    // histogram 값). 디버그 보기·고정 노출은 커브를 쓰지 않는다(51.4.6절 PP1f1 — UE
    // IsCurveLUTUsed).
    const bool metered = !parameters.manual || histogramPass;
    const bool masked = !chain.meterMask.IsNull() && metered;
    const bool curved = parameters.curveLut;
    GraphTexture meterMask = chain.meterMask;
    if (!masked && metered) {
        auto empty = AddEmptyTexture(graph, 1, PostExposureFormat, "PostMeterMaskEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        meterMask = empty.Value();
    }

    // 커브 LUT(51.4.6절 PP1f2 — UE IsCurveLUTUsed·CreateCurveLUT): 쓰지 않으면 흰 한 칸(UE
    // WhiteDummy — 배율·치우침 0이라 셰이더가 늘 1을 읽는다).
    GraphTexture curveLut{};
    {
        uint16 halves[ExposureCurveLutMaxSamples];
        const Span<uint16> samples(halves, parameters.curveLutSamples);
        if (curved) {
            (void)BakeExposureCurveLut(settings.autoExposureBiasCurve, parameters.curveLutMinX,
                                       parameters.curveLutMaxX, samples);
        } else {
            halves[0] = platform::PlatformMath::FloatToHalf(1.0f);
        }

        graphics::TextureDesc lutDesc;
        lutDesc.width = parameters.curveLutSamples;
        lutDesc.height = 1;
        lutDesc.format = ExposureCurveLutFormat;
        lutDesc.usage = graphics::TextureUsage::Sampled;
        auto lut = graph.CreateTexture(lutDesc,
                                       curved ? "PostExposureCurveLut" : "PostExposureCurveWhite");
        if (!lut) {
            return Result<PostChainOutputs>::Failure(lut.Error());
        }

        if (auto uploaded =
                graph.UploadTexture(lut.Value(), 0,
                                    Span<const uint8>(reinterpret_cast<const uint8*>(halves),
                                                      samples.Size() * sizeof(uint16)));
            !uploaded) {
            return Result<PostChainOutputs>::Failure(uploaded.Error());
        }

        curveLut = lut.Value();
    }

    const float curveConstants[4] = {
        static_cast<float>(parameters.curveLutScale), static_cast<float>(parameters.curveLutBias),
        static_cast<float>(1.0 / parameters.luminanceMax), masked ? 1.0f : 0.0f};

    // histogram(PC6 — 입력은 처리 해상도 장면 색, UE PostProcessing.cpp:1380): 수동·Basic 노출은
    // 읽지 않으므로 빈 행 하나다(HDR 가시화가 켜면 만든다 — 51.4.5절 PP1e3).
    // illuminance 노출 view(51.4.6절 PP1f4 — UE :1382–1392)는 illuminance 텍스처(휘도 하나 — 가중
    // (1, 0, 0))를, 그 텍스처가 없으면 전체 해상도 장면 색(TAA 앞)을 센다.
    const bool illuminanceExposure = UsesExposureIlluminance(
        inputs.eyeAdaptation.illuminance,
        ResolveAutoExposureMethod(settings.exposureMethod, inputs.eyeAdaptation));
    GraphTexture histogramSource = outputs.processingSceneColor;
    IntVec2 histogramMin;
    IntVec2 histogramSize = processingSize;
    shader::ShaderFloat4 histogramWeights = exposureWeights;
    ExposureIlluminanceRect illuminanceRect;
    if (illuminanceExposure && !inputs.exposureIlluminance.IsNull()) {
        illuminanceRect =
            ExposureIlluminanceViewRect(inputs.viewRectMin, inputs.renderSize,
                                        inputs.eyeAdaptation.illuminance.downscaleFactor);
        histogramSource = inputs.exposureIlluminance;
        histogramMin = illuminanceRect.min;
        histogramSize = illuminanceRect.size;
        histogramWeights = {1.0f, 0.0f, 0.0f, 0.0f};
    } else if (illuminanceExposure) {
        histogramSource = inputs.sceneColor;
        histogramMin = inputs.viewRectMin;
        histogramSize = inputs.renderSize;
    }

    const uint32 tileX = PostHistogramGroupSizeX * PostHistogramLoopSize;
    const uint32 tileY = PostHistogramGroupSizeY * PostHistogramLoopSize;
    const ComputeGroupCount histogramGroups = GroupCountFor(
        static_cast<uint32>(histogramSize.x), static_cast<uint32>(histogramSize.y), tileX, tileY);
    if (!histogramPass) {
        auto empty = AddEmptyTexture(graph, PostHistogramBucketCount, PostHistogramFormat,
                                     "PostHistogramEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        outputs.histogram = empty.Value();
    } else {
        outputs.histogramRows = histogramGroups.x * histogramGroups.y;
        auto histogram = CreatePostTexture(graph, graphics::TextureDimension::Texture2D,
                                           PostHistogramBucketCount, outputs.histogramRows, 1,
                                           PostHistogramFormat, "PostHistogram");
        if (!histogram) {
            return Result<PostChainOutputs>::Failure(histogram.Error());
        }

        auto write = WriteView(graph, histogram.Value());
        if (!write) {
            return Result<PostChainOutputs>::Failure(write.Error());
        }

        PostComputeDispatch<PostHistogramConstants> dispatch;
        const bool debugOutput = inputs.eyeAdaptation.illuminance.debugOutput;
        dispatch.pipeline = debugOutput ? opened.histogramDebug : opened.histogram;
        dispatch.readSlots[0] =
            debugOutput ? opened.histogramDebugSceneColorSlot : opened.histogramSceneColorSlot;
        dispatch.reads[0] = histogramSource;
        dispatch.readSlots[1] =
            debugOutput ? opened.histogramDebugMaskSlot : opened.histogramMaskSlot;
        dispatch.reads[1] = meterMask;
        dispatch.readCount = 2;
        dispatch.target = write.Value();
        dispatch.groups = histogramGroups;
        dispatch.what = "histogram";
        dispatch.constants.rect = {histogramMin.x, histogramMin.y, histogramMin.x + histogramSize.x,
                                   histogramMin.y + histogramSize.y};
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.luminanceMin),
                                        oneOverPreExposure};
        dispatch.constants.weights = {histogramWeights.x, histogramWeights.y, histogramWeights.z,
                                      static_cast<float>(parameters.blackBucketInfluence)};
        dispatch.constants.area = {
            1.0f / (static_cast<float>(histogramSize.x) * static_cast<float>(histogramSize.y)),
            0.0f, 0.0f, 0.0f};
        dispatch.constants.groups = {histogramGroups.x, 0, 0, 0};
        dispatch.constants.mask = {masked ? 1u : 0u, 0, 0, 0};
        GraphPassAccesses accesses(graph);
        if (debugOutput) {
            // histogram과 같은 pass가 쓰므로 읽는 pass가 없어도 남는다(GPU capture로 본다 — UE와
            // 같다).
            auto debugTexture = CreatePostTexture(graph, graphics::TextureDimension::Texture2D,
                                                  static_cast<uint32>(histogramSize.x),
                                                  static_cast<uint32>(histogramSize.y), 1,
                                                  PostHistogramFormat, "ExposureHistogramDebug");
            if (!debugTexture) {
                return Result<PostChainOutputs>::Failure(debugTexture.Error());
            }

            auto debugWrite = WriteView(graph, debugTexture.Value());
            if (!debugWrite) {
                return Result<PostChainOutputs>::Failure(debugWrite.Error());
            }

            dispatch.target2 = debugWrite.Value();
            accesses.TextureView(dispatch.target2, graphics::ResourceAccess::UavCompute);
            outputs.histogramDebug = debugTexture.Value();
        }

        accesses.Texture(histogramSource, graphics::ResourceAccess::SrvCompute)
            .Texture(meterMask, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(PostHistogramPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        outputs.histogram = histogram.Value();
    }

    // HDR 가시화의 축소 histogram(51.4.5절 PP1e3 — UE PostProcessHistogramReduce 출력 자리)이다.
    if (visualizeHdr) {
        auto reduced = CreatePostTexture(graph, graphics::TextureDimension::Texture2D,
                                         PostHistogramBucketCount, 1, 1, PostHistogramFormat,
                                         "PostHistogramReduced");
        if (!reduced) {
            return Result<PostChainOutputs>::Failure(reduced.Error());
        }

        auto write = WriteView(graph, reduced.Value());
        if (!write) {
            return Result<PostChainOutputs>::Failure(write.Error());
        }

        PostComputeDispatch<PostHistogramReduceConstants> dispatch;
        dispatch.pipeline = opened.histogramReduce;
        dispatch.readSlots[0] = opened.histogramReduceInputSlot;
        dispatch.reads[0] = outputs.histogram;
        dispatch.readCount = 1;
        dispatch.target = write.Value();
        dispatch.groups = {1, 1, 1};
        dispatch.what = "histogram reduce";
        dispatch.constants.rows = {outputs.histogramRows, 0, 0, 0};
        GraphPassAccesses accesses(graph);
        accesses.Texture(outputs.histogram, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(PostHistogramReducePassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        outputs.visualizeHdrHistogram = reduced.Value();
    }

    // 노출: 이력이 없으면 빈 1×1을 묶는다(셰이더는 읽지 않는다 — 앞에서 만든 빈 노출이 있으면
    // 그것).
    const bool hasHistory = !chain.previousExposure.IsNull();
    GraphTexture previous = chain.previousExposure;
    if (!hasHistory && !noExposure.IsNull()) {
        previous = noExposure;
    } else if (!hasHistory) {
        auto empty = AddEmptyTexture(graph, 1, PostExposureFormat, "PostExposureEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        previous = empty.Value();
    }

    auto exposure = CreatePostTexture(graph, graphics::TextureDimension::Texture2D, 1, 1, 1,
                                      PostExposureFormat, "PostExposure");
    if (!exposure) {
        return Result<PostChainOutputs>::Failure(exposure.Error());
    }

    auto exposureWrite = WriteView(graph, exposure.Value());
    if (!exposureWrite) {
        return Result<PostChainOutputs>::Failure(exposureWrite.Error());
    }

    // 평균 지역 노출(51.4.3절 PP1c1 — UE EyeAdaptationBuffer[1])은 노출 CS가 두 번째 쓰기 대상으로
    // 쓴다.
    auto averageLocal = CreatePostTexture(graph, graphics::TextureDimension::Texture2D, 1, 1, 1,
                                          PostExposureFormat, "PostAverageLocalExposure");
    if (!averageLocal) {
        return Result<PostChainOutputs>::Failure(averageLocal.Error());
    }

    auto averageLocalWrite = WriteView(graph, averageLocal.Value());
    if (!averageLocalWrite) {
        return Result<PostChainOutputs>::Failure(averageLocalWrite.Error());
    }

    if (parameters.basic) {
        // Basic 노출(51.4.2절 PP1b2 — UE AddBasicEyeAdaptationPass): 장면 사슬 마지막 단 알파.
        const GraphTexture last = outputs.sceneChain[PostSceneChainStageCount - 1];
        const IntVec2 lastSize = chainSizes[PostSceneChainStageCount - 1];
        PostComputeDispatch<BasicEyeAdaptationConstants> dispatch;
        dispatch.pipeline = opened.basicEyeAdaptation;
        dispatch.readSlots[0] = opened.basicColorSlot;
        dispatch.reads[0] = last;
        dispatch.readSlots[1] = opened.basicPreviousSlot;
        dispatch.reads[1] = previous;
        dispatch.readSlots[2] = opened.basicCurveSlot;
        dispatch.reads[2] = curveLut;
        dispatch.readSlots[3] = opened.basicMaskSlot;
        dispatch.reads[3] = meterMask;
        dispatch.readCount = 4;
        dispatch.target = exposureWrite.Value();
        dispatch.target2 = averageLocalWrite.Value();
        dispatch.hasBlock = true;
        dispatch.blockSlot = opened.basicLocalExposureSlot;
        dispatch.localExposure = localBlock;
        dispatch.groups = ComputeGroupCount{1, 1, 1};
        dispatch.what = "basic eye adaptation";
        const bool force = chain.forceTarget || !hasHistory || parameters.alwaysForceTarget;
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.blackBucketInfluence), 0.0f};
        dispatch.constants.luminance = {
            static_cast<float>(parameters.minAverageLuminance),
            static_cast<float>(parameters.maxAverageLuminance),
            static_cast<float>(parameters.compensation * parameters.compensationCurve),
            chain.deltaTime};
        dispatch.constants.speed = {static_cast<float>(parameters.speedUp),
                                    static_cast<float>(parameters.speedDown),
                                    static_cast<float>(parameters.exponentialUpM),
                                    static_cast<float>(parameters.exponentialDownM)};
        dispatch.constants.control = {static_cast<float>(parameters.startDistance),
                                      force ? 1.0f : 0.0f, 0.0f, hasHistory ? 1.0f : 0.0f};
        dispatch.constants.rect = {static_cast<uint32>(lastSize.x), static_cast<uint32>(lastSize.y),
                                   0, 0};
        dispatch.constants.curve = {curveConstants[0], curveConstants[1], curveConstants[2],
                                    curveConstants[3]};
        GraphPassAccesses accesses(graph);
        accesses.Texture(last, graphics::ResourceAccess::SrvCompute)
            .Texture(previous, graphics::ResourceAccess::SrvCompute)
            .Texture(curveLut, graphics::ResourceAccess::SrvCompute)
            .Texture(meterMask, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute)
            .TextureView(dispatch.target2, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(BasicEyeAdaptationPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    } else {
        PostComputeDispatch<EyeAdaptationConstants> dispatch;
        dispatch.pipeline = opened.eyeAdaptation;
        dispatch.readSlots[0] = opened.eyeHistogramSlot;
        dispatch.reads[0] = outputs.histogram;
        dispatch.readSlots[1] = opened.eyePreviousSlot;
        dispatch.reads[1] = previous;
        dispatch.readSlots[2] = opened.eyeCurveSlot;
        dispatch.reads[2] = curveLut;
        dispatch.readCount = 3;
        dispatch.target = exposureWrite.Value();
        dispatch.target2 = averageLocalWrite.Value();
        dispatch.hasBlock = true;
        dispatch.blockSlot = opened.eyeLocalExposureSlot;
        dispatch.localExposure = localBlock;
        dispatch.groups = ComputeGroupCount{1, 1, 1};
        dispatch.what = "eye adaptation";
        const bool force = chain.forceTarget || !hasHistory || parameters.alwaysForceTarget;
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.lowPercent),
                                        static_cast<float>(parameters.highPercent)};
        dispatch.constants.luminance = {
            static_cast<float>(parameters.minAverageLuminance),
            static_cast<float>(parameters.maxAverageLuminance),
            static_cast<float>(parameters.compensation * parameters.compensationCurve),
            chain.deltaTime};
        dispatch.constants.speed = {static_cast<float>(parameters.speedUp),
                                    static_cast<float>(parameters.speedDown),
                                    static_cast<float>(parameters.exponentialUpM),
                                    static_cast<float>(parameters.exponentialDownM)};
        dispatch.constants.control = {static_cast<float>(parameters.startDistance),
                                      force ? 1.0f : 0.0f, parameters.manual ? 1.0f : 0.0f,
                                      hasHistory ? 1.0f : 0.0f};
        dispatch.constants.rows = {outputs.histogramRows, 0, 0, 0};
        dispatch.constants.curve = {curveConstants[0], curveConstants[1], curveConstants[2], 0.0f};
        GraphPassAccesses accesses(graph);
        accesses.Texture(outputs.histogram, graphics::ResourceAccess::SrvCompute)
            .Texture(previous, graphics::ResourceAccess::SrvCompute)
            .Texture(curveLut, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute)
            .TextureView(dispatch.target2, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(EyeAdaptationPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    }

    outputs.exposure = exposure.Value();
    outputs.averageLocalExposure = averageLocal.Value();
    // 노출 readback 판(51.4.1절 PP1a — 노출 texel·평균 지역 노출의 bit, 다음 프레임에 요청)이다.
    if (chain.exposureReadback) {
        graphics::TextureDesc boardDesc;
        boardDesc.width = ExposureReadbackWidth;
        boardDesc.height = 1;
        boardDesc.format = PostExposureReadbackFormat;
        boardDesc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
        auto board = graph.CreateTexture(boardDesc, "PostExposureReadback");
        if (!board) {
            return Result<PostChainOutputs>::Failure(board.Error());
        }

        auto boardWrite = WriteView(graph, board.Value());
        if (!boardWrite) {
            return Result<PostChainOutputs>::Failure(boardWrite.Error());
        }

        // 상수가 없는 CS다(평균 지역 노출은 텍스처 — 51.4.3절 PP1c1).
        const graphics::PipelineHandle pipeline = opened.exposureReadback;
        const uint32 exposureSlot = opened.exposureReadbackExposureSlot;
        const uint32 localSlot = opened.exposureReadbackLocalSlot;
        const GraphTexture exposureRead = outputs.exposure;
        const GraphTexture localRead = outputs.averageLocalExposure;
        const GraphTextureView target = boardWrite.Value();
        GraphPassAccesses accesses(graph);
        accesses.Texture(exposureRead, graphics::ResourceAccess::SrvCompute)
            .Texture(localRead, graphics::ResourceAccess::SrvCompute)
            .TextureView(target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(PostExposureReadbackPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [=](GraphPassContext& pass) noexcept {
                                           graphics::CommandContext& commands = pass.Commands();
                                           commands.SetPipeline(pipeline);
                                           commands.SetTexture(graphics::ShaderStage::Compute,
                                                               exposureSlot,
                                                               pass.Texture(exposureRead));
                                           commands.SetTexture(graphics::ShaderStage::Compute,
                                                               localSlot, pass.Texture(localRead));
                                           commands.SetWritableTexture(0, pass.View(target));
                                           commands.Dispatch(1, 1, 1);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        outputs.exposureReadback = board.Value();
    }

    // exposure fusion(51.4.4절 PP1d — UE PostProcessing.cpp:1459–1468): 노출 뒤, tone map과 같은
    // 장면 색 사각형으로 만든다. tone map이 읽지 않으면 빈 2D를 묶는다.
    GraphTexture fusionTexture{};
    if (local.fusion) {
        ExposureFusionStep fusion;
        fusion.sceneColor = chain.sceneColor;
        fusion.sceneMin = chain.viewRectMin;
        fusion.renderSize = chain.renderSize;
        fusion.sceneExtent = chain.sceneColorExtent;
        fusion.exposure = outputs.exposure;
        fusion.settings = &settings;
        fusion.eye = &parameters;
        fusion.local = &local;
        fusion.targetLuminance = chain.exposureFusionTargetLuminance;
        fusion.levels = chain.exposureFusionLevels;
        fusion.oneOverPreExposure = oneOverPreExposure;
        if (auto added = AddExposureFusion(graph, opened, fusion, outputs); !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        fusionTexture = outputs.exposureFusion;
    }

    // bloom(PC7): 세기 0이면 없다. 없으면 tone map이 읽지 않을 빈 1×1을 묶는다. setup이 없으면
    // 장면 사슬을 그대로 쓰고(UE PostProcessing.cpp:1530), threshold나 지역 노출 적용(51.4.3절
    // PP1c2)이 있으면 처리 해상도 장면 색에 setup pass를 건 뒤 bloom 사슬을 만든다(UE :1522–1561).
    if (convolution != nullptr) {
        ConvolutionBloomStep step;
        step.oneOverPreExposure = oneOverPreExposure;
        step.noExposure = noExposure;
        step.emptyLocal = emptyLocal;
        step.local = localBloom ? &localReads : nullptr;
        step.localExposure = localBloom ? localBlock : LocalExposureConstants{};
        if (auto added =
                AddConvolutionBloom(graph, cache, opened, chain, *convolution, step, outputs);
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    }

    if (bloomChainNeeded) {
        GraphTexture bloomChain[PostSceneChainStageCount];
        if (bloomSetupPass) {
            DownsampleStep step;
            step.input = outputs.processingSceneColor;
            step.inputSize = processingSize;
            step.inputExtent = processingSize;
            step.outputSize = processingSize;
            step.mode = BloomDownsampleMode::Setup;
            step.threshold = bloomThreshold;
            step.thresholdValue = settings.bloomThreshold;
            step.exposure = outputs.exposure;
            step.local = localBloom ? localReads : emptyLocal;
            if (localBloom) {
                step.localExposure = localBlock;
            }

            step.pass = &BloomSetupPassName;
            step.name = "BloomSetup";
            auto setup = AddDownsample(graph, opened, step, oneOverPreExposure);
            if (!setup) {
                return Result<PostChainOutputs>::Failure(setup.Error());
            }

            outputs.bloomSetup = setup.Value();
            bloomChain[0] = setup.Value();
            // 넷 평균 단은 노출을 읽지 않으므로 빈 노출을 묶는다(노출 pass에 의존을 만들지 않는다).
            if (auto added =
                    AddDownsampleChain(graph, opened, bloomChain, chainSizes, noExposure,
                                       emptyLocal, BloomDownsamplePassName, "BloomDownsample",
                                       oneOverPreExposure, chain.downsampleChainQuality);
                !added) {
                return Result<PostChainOutputs>::Failure(added.Error());
            }
        } else {
            for (uint32 stage = 0; stage < PostSceneChainStageCount; ++stage) {
                bloomChain[stage] = outputs.sceneChain[stage];
            }
        }

        if (convolution == nullptr) {
            outputs.bloomSize = chainSizes[0];
        }

        if (bloomPlanned) {
            auto bloom = AddBloomPasses(graph, opened, bloomPlan, bloomChain);
            if (!bloom) {
                return Result<PostChainOutputs>::Failure(bloom.Error());
            }

            outputs.bloom = bloom.Value();
        }

        if (lensFlares) {
            const uint32 stage = LensFlareSourceStage(chain.lens->settings.lensFlareQuality);
            LensFlareInputs flareInputs;
            flareInputs.source = bloomChain[stage];
            flareInputs.sourceSize = chainSizes[stage];
            flareInputs.bloom = outputs.bloom;
            flareInputs.outputSize = outputs.bloomSize;
            auto flares = AddLensFlarePasses(graph, cache, settings, *chain.lens, flareInputs);
            if (!flares) {
                return Result<PostChainOutputs>::Failure(flares.Error());
            }

            outputs.bloomBeforeLensFlare = outputs.bloom;
            outputs.lensFlareBlur = flares.Value().blur;
            outputs.bloom = flares.Value().color;
        }
    }

    const bool hasBloom = !outputs.bloom.IsNull();
    GraphTexture bloomTexture = outputs.bloom;
    if (!hasBloom) {
        auto empty = AddEmptyTexture(graph, 1, PostBloomFormat, "BloomEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        bloomTexture = empty.Value();
    }

    GraphTexture bloomApply = outputs.bloomApply;
    if (bloomApply.IsNull()) {
        auto empty = AddEmptyTexture(graph, 1, BloomSpectrumFormat, "BloomApplyEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        bloomApply = empty.Value();
    }

    // 톤 매핑 LUT(51.8절 PP5a)다. 입력이 없으면 기본 view 설정이다.
    const PostColorInputs defaultColor;
    const PostColorInputs& colorInputs = chain.color != nullptr ? *chain.color : defaultColor;
    // 표시 대상과 그 앞 중간의 형식이다(51.8.15절 PP5d1).
    const ViewDisplayOutput& output = colorInputs.output;
    const bool floatOutput = IsFloatDisplayOutput(output);
    const graphics::PixelFormat ldrFormat = IntermediateOutputFormat(output);
    // tone map을 대신하는 머티리얼(51.9.6절 PP6c)이다. 그렸으면 LUT와 tone map을 하지 않는다.
    // 그리지 못했으면 내장 tone map이 돈다.
    GraphTexture replacedTonemap{};
    const bool replacesTonemap = hasMaterials(material::BlendableLocation::ReplacingTonemapper);
    if (replacesTonemap) {
        PostMaterialStage stage;
        stage.location = material::BlendableLocation::ReplacingTonemapper;
        stage.inputs[0] = sceneColorImage();
        if (hasBloom) {
            stage.inputs[2] =
                PostMaterialImage{outputs.bloom, PostMaterialRect{IntVec2(0, 0), outputs.bloomSize,
                                                                  outputs.bloomSize}};
        }

        stage.exposure = outputs.exposure;
        stage.format = ldrFormat;
        stage.output = PostMaterialRect{IntVec2(0, 0), chain.renderSize, chain.renderSize};
        auto drawn = materials->AddPasses(stage);
        if (!drawn) {
            return Result<PostChainOutputs>::Failure(drawn.Error());
        }

        if (drawn.Value().drawn) {
            replacedTonemap = drawn.Value().image.texture;
        }
    }

    // tone map(PC8) → FXAA(PC9)나 SMAA → spatial upscale(PC10)(29.8절). 마지막 pass만 표시 대상의
    // 출력 사각형에 쓰고 앞 pass는 render 크기 LDR 중간(원점 사각형, 부호화 값)에 쓴다. DOF·motion
    // blur 가시화는 FXAA를 끈다(51.5.11절 PP2f, 51.6.8절 PP3d — UE PostProcessing.cpp:770). SMAA는
    // 끄지 않는다(UE와 같다). gamma만 사슬은 둘을 하지 않는다.
    const PostMotionVisualizationInputs* const motionView = chain.motionVisualization;
    const bool visualizeMotionBlur =
        motionView != nullptr && motionView->motionBlur != nullptr && !chain.gammaOnly;
    const bool visualizeReprojection = motionView != nullptr && motionView->reprojection;
    const bool visualizePolyte = chain.polyteVisualization != nullptr && !chain.gammaOnly;
    const bool visualizeVirtualShadow =
        chain.virtualShadowVisualization != nullptr && !chain.gammaOnly;
    const bool visualizeLayers = chain.layeredVisualization != nullptr && !chain.gammaOnly;
    const bool visualizeDof = chain.depthOfFieldVisualization != nullptr && !chain.gammaOnly;
    const bool visualizeColorGrading = chain.visualizeColorGrading && !chain.gammaOnly;
    const bool fxaa =
        settings.antiAliasing == AntiAliasingMethod::Fxaa && !visualizeDof && !visualizeMotionBlur;
    const bool smaa = settings.antiAliasing == AntiAliasingMethod::Smaa;
    // 후처리 머티리얼은 표시 대상에 쓰지 않는다. 표시 부호화와 알파 반전은 마지막 upscale 단이
    // 하고, 크기가 같으면 texel을 그대로 옮긴다.
    const bool resized = outputSize.x != chain.renderSize.x || outputSize.y != chain.renderSize.y;
    const bool afterTonemapping =
        hasMaterials(material::BlendableLocation::SceneColorAfterTonemapping);
    const bool upscale = resized || replacesTonemap || afterTonemapping;
    // super resolution 가시화의 칸 이름(54.9절)이다.
    const bool labelsSuperResolution =
        chain.visualizeSuperResolution &&
        IsSuperResolutionOverview(ResolveSuperResolutionVisualization(settings.superResolution));
    const bool overlaysText = chain.overlayText != nullptr && !chain.overlayText->Lines().IsEmpty();
    // 알파 전파와 반전(46.4절 HO1): 반전은 마지막 단만 한다.
    const bool propagateAlpha = settings.propagateAlpha;
    PostChainStages stages;
    stages.fxaa = fxaa;
    stages.smaa = smaa;
    stages.visualizePolyte = visualizePolyte;
    stages.visualizeVirtualShadow = visualizeVirtualShadow;
    stages.visualizeLayers = visualizeLayers;
    stages.visualizeSuperResolution = labelsSuperResolution;
    stages.visualizeMotionBlur = visualizeMotionBlur;
    stages.visualizeDepthOfField = visualizeDof;
    stages.visualizeColorGrading = visualizeColorGrading;
    stages.visualizeHdr = visualizeHdr;
    stages.visualizeLocalExposure = visualize;
    stages.visualizeReprojection = visualizeReprojection;
    stages.overlayText = overlaysText;
    stages.upscale = upscale;
    const PostChainStage lastStage = PostChainLastStage(stages);
    const bool invertAlpha = propagateAlpha && chain.alphaInvert;
    PostStageTarget display;
    display.display = true;
    display.format = DisplayOutputFormat(output);
    display.min = chain.outputRectMin;
    display.size = chain.renderSize;
    display.load = chain.clearOutput ? GraphLoadAction::Clear : GraphLoadAction::Load;
    PostStageTarget tonemapTarget = display;
    if (!replacedTonemap.IsNull()) {
        tonemapTarget.display = false;
        tonemapTarget.texture = replacedTonemap;
        tonemapTarget.format = ldrFormat;
        tonemapTarget.min = IntVec2(0, 0);
        outputs.tonemapLdr = replacedTonemap;
    } else if (lastStage != PostChainStage::Tonemap) {
        auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostTonemapLdr");
        if (!ldr) {
            return Result<PostChainOutputs>::Failure(ldr.Error());
        }

        tonemapTarget = ldr.Value();
        outputs.tonemapLdr = tonemapTarget.texture;
    }

    const float width = static_cast<float>(chain.renderSize.x);
    const float height = static_cast<float>(chain.renderSize.y);
    // 지역 노출(51.4.3절 PP1c2): gamma만 tone map에는 쓰지 않는다(UE #error 조합 — 0 블록).
    const bool tonemapLocal = (local.enabled || local.fusion) && !chain.gammaOnly;
    if (!tonemapLocal || !local.fusion) {
        auto empty = AddEmptyTexture(graph, 1, PostBloomFormat, "ExposureFusionEmpty");
        if (!empty) {
            return Result<PostChainOutputs>::Failure(empty.Error());
        }

        fusionTexture = empty.Value();
    }

    if (replacedTonemap.IsNull()) {
        auto colorLut = AddColorLutPasses(graph, cache, opened.color, settings, colorInputs);
        if (!colorLut) {
            return Result<PostChainOutputs>::Failure(colorLut.Error());
        }

        outputs.lut = colorLut.Value().lut;
        outputs.acesLut = colorLut.Value().acesLut;
        const uint32 lutSize = colorLut.Value().size;

        PostTonemapConstants constants;
        constants.rect = {chain.viewRectMin.x, chain.viewRectMin.y, tonemapTarget.min.x,
                          tonemapTarget.min.y};
        // 렌즈·필름 효과(51.7.3절 PP4a)다. gamma만 tone map은 하나도 쓰지 않는다.
        auto lensEmpty = AddEmptyTexture(graph, 1, PostBloomFormat, "PostLensEmpty");
        if (!lensEmpty) {
            return Result<PostChainOutputs>::Failure(lensEmpty.Error());
        }

        PostLensPlan lensPlan;
        lensPlan.viewSize = chain.renderSize;
        lensPlan.frameIndex = chain.frameIndex;
        lensPlan.hasBloom = hasBloom;
        auto preparedLens =
            PrepareTonemapLens(graph, cache, settings, chain.gammaOnly ? nullptr : chain.lens,
                               lensPlan, lensEmpty.Value());
        if (!preparedLens) {
            return Result<PostChainOutputs>::Failure(preparedLens.Error());
        }

        const TonemapLens lens = preparedLens.Value();
        const VignetteSpace vignette =
            ComputeVignetteSpace(settings.lens.vignetteType, chain.renderSize);
        constants.outputScale = {1.0f / width, 1.0f / height,
                                 lens.vignette ? settings.vignetteIntensity : 0.0f,
                                 oneOverPreExposure};
        constants.vignette = {vignette.scaleX, vignette.scaleY, static_cast<float>(lutSize),
                              tonemapTarget.display ? 0.0f : 1.0f};
        constants.bloom = {hasBloom ? static_cast<float>(outputs.bloomSize.x) : 1.0f,
                           hasBloom ? static_cast<float>(outputs.bloomSize.y) : 1.0f,
                           hasBloom ? 1.0f : 0.0f, chain.gammaOnly ? 1.0f : 0.0f};
        // sharpen은 UE GetSharpenSetting처럼 [0, 10]으로 자른다(NaN·음수는 끔).
        const float sharpen = settings.sharpen > 0.0f ? (settings.sharpen < PostSettings::MaxSharpen
                                                             ? settings.sharpen
                                                             : PostSettings::MaxSharpen)
                                                      : 0.0f;
        double grainX = 0.0;
        double grainY = 0.0;
        PostGrainOffset(chain.frameIndex, grainX, grainY);
        constants.finish = {sharpen / PostSharpenDivisor,
                            floatOutput ? 0.0f : PostQuantizationDitherWidth(settings),
                            static_cast<float>(grainX), static_cast<float>(grainY)};
        constants.grain = {1.0f / static_cast<float>(chain.sceneColorExtent.x),
                           1.0f / static_cast<float>(chain.sceneColorExtent.y), width, height};
        constants.alpha = {propagateAlpha ? 1.0f : 0.0f,
                           invertAlpha && lastStage == PostChainStage::Tonemap ? 1.0f : 0.0f,
                           colorLut.Value().pqShaper ? 1.0f : 0.0f,
                           outputs.bloomApply.IsNull() ? 0.0f : 1.0f};
        // float 출력의 LUT는 PQ 신호다. HDR는 paper white를, 선형 출력은 100 nit을 1로 본다.
        const bool hdrOutput = output.encoding == DisplayEncoding::Hdr;
        constants.display = {
            floatOutput ? 1.0f : 0.0f,
            1.0f / (hdrOutput ? output.paperWhiteNits : static_cast<float>(AcesReferenceNits)),
            hdrOutput ? 1.0f : 0.0f, 1.0f / output.displayGamma};
        const LocalExposureReads tonemapReads = tonemapLocal ? localReads : emptyLocal;
        const LocalExposureConstants tonemapBlock =
            tonemapLocal ? localBlock : LocalExposureConstants{};
        GraphPassAccesses accesses(graph);
        accesses.Texture(chain.sceneColor, graphics::ResourceAccess::SrvGraphics)
            .Texture(outputs.exposure, graphics::ResourceAccess::SrvGraphics)
            .Texture(outputs.lut, graphics::ResourceAccess::SrvGraphics)
            .Texture(bloomTexture, graphics::ResourceAccess::SrvGraphics)
            .Texture(bloomApply, graphics::ResourceAccess::SrvGraphics)
            .Texture(tonemapReads.grid, graphics::ResourceAccess::SrvGraphics)
            .Texture(tonemapReads.blurred, graphics::ResourceAccess::SrvGraphics)
            .Texture(fusionTexture, graphics::ResourceAccess::SrvGraphics);
        for (uint32 index = 0; index < PostLensTextureCount; ++index) {
            // 같은 텍스처를 두 번 선언하지 않는다(쓰지 않는 자리는 모두 같은 빈 텍스처다).
            bool declared = false;
            for (uint32 before = 0; before < index; ++before) {
                declared = declared || lens.textures[before] == lens.textures[index];
            }

            if (!declared) {
                accesses.Texture(lens.textures[index], graphics::ResourceAccess::SrvGraphics);
            }
        }

        AddStageTarget(accesses, inputs, tonemapTarget);
        const graphics::Viewport viewport = StageViewport(tonemapTarget);
        const graphics::ScissorRect scissor = StageScissor(tonemapTarget);
        const GraphTexture sceneColor = chain.sceneColor;
        const GraphTexture exposureTexture = outputs.exposure;
        const GraphTexture lutTexture = outputs.lut;
        const uint32 sceneSlot = opened.tonemapSceneColorSlot;
        const uint32 exposureSlot = opened.tonemapExposureSlot;
        const uint32 lutSlot = opened.tonemapLutSlot;
        const uint32 bloomSlot = opened.tonemapBloomSlot;
        const uint32 bloomApplySlot = opened.tonemapBloomApplySlot;
        const uint32 gridSlot = opened.tonemapGridSlot;
        const uint32 blurredSlot = opened.tonemapBlurredSlot;
        const uint32 blockSlot = opened.tonemapLocalExposureSlot;
        const uint32 fusionSlot = opened.tonemapFusionSlot;
        const uint32 lensSlot = opened.tonemapLensSlot;
        const uint32 dirtSlot = opened.tonemapLensTextureSlots[0];
        const uint32 vignetteSlot = opened.tonemapLensTextureSlots[1];
        const uint32 grainSlot = opened.tonemapLensTextureSlots[2];
        const uint32 grainSumSlot = opened.tonemapLensTextureSlots[3];
        auto added = graph.AddFullscreenPass(
            PostTonemapPassName, GraphPassFlags::None, accesses, cache,
            WithColorFormat(opened.tonemapRequest, tonemapTarget.format),
            [=](GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport(viewport);
                commands.SetScissor(scissor);
                commands.SetTexture(graphics::ShaderStage::Pixel, sceneSlot,
                                    pass.Texture(sceneColor));
                commands.SetTexture(graphics::ShaderStage::Pixel, exposureSlot,
                                    pass.Texture(exposureTexture));
                commands.SetTexture(graphics::ShaderStage::Pixel, lutSlot,
                                    pass.Texture(lutTexture));
                commands.SetTexture(graphics::ShaderStage::Pixel, bloomSlot,
                                    pass.Texture(bloomTexture));
                commands.SetTexture(graphics::ShaderStage::Pixel, bloomApplySlot,
                                    pass.Texture(bloomApply));
                commands.SetTexture(graphics::ShaderStage::Pixel, gridSlot,
                                    pass.Texture(tonemapReads.grid));
                commands.SetTexture(graphics::ShaderStage::Pixel, blurredSlot,
                                    pass.Texture(tonemapReads.blurred));
                commands.SetTexture(graphics::ShaderStage::Pixel, fusionSlot,
                                    pass.Texture(fusionTexture));
                commands.SetTexture(graphics::ShaderStage::Pixel, dirtSlot,
                                    pass.Texture(lens.textures[0]));
                commands.SetTexture(graphics::ShaderStage::Pixel, vignetteSlot,
                                    pass.Texture(lens.textures[1]));
                commands.SetTexture(graphics::ShaderStage::Pixel, grainSlot,
                                    pass.Texture(lens.textures[2]));
                commands.SetTexture(graphics::ShaderStage::Pixel, grainSumSlot,
                                    pass.Texture(lens.textures[3]));
                if (!commands.SetConstantData(
                        graphics::ShaderStage::Pixel, lensSlot,
                        Span<const uint8>(reinterpret_cast<const uint8*>(&lens.constants),
                                          sizeof(lens.constants)))) {
                    Log::Error(LogRenderer,
                               "Renderer post tone map lens constants could not be set; "
                               "the tone map draws with unset lens constants");
                }

                if (!commands.SetConstantData(
                        graphics::ShaderStage::Pixel, blockSlot,
                        Span<const uint8>(reinterpret_cast<const uint8*>(&tonemapBlock),
                                          sizeof(tonemapBlock)))) {
                    Log::Error(
                        LogRenderer,
                        "Renderer post tone map local exposure constants could not be set; the "
                        "tone map draws with unset local exposure constants");
                }

                if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                    Log::Error(LogRenderer, "Renderer post tone map constants could not be set");
                }
            });
        if (!added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    }

    GraphTexture current = tonemapTarget.texture;
    if (fxaa) {
        PostStageTarget fxaaTarget = display;
        if (lastStage != PostChainStage::Fxaa) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostFxaaLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            fxaaTarget = ldr.Value();
            outputs.fxaaLdr = fxaaTarget.texture;
        }

        PostFxaaConstants fxaaConstants;
        fxaaConstants.area = {fxaaTarget.min.x, fxaaTarget.min.y, propagateAlpha ? 1 : 0,
                              invertAlpha && lastStage == PostChainStage::Fxaa ? 1 : 0};
        fxaaConstants.extents = {width, height, 0.0f, 0.0f};
        fxaaConstants.quality = {PostFxaaSubpix, PostFxaaEdgeThreshold, PostFxaaEdgeThresholdMin,
                                 fxaaTarget.display ? 1.0f : 0.0f};
        auto pass = AddLdrStage(graph, cache, PostFxaaPassName, opened.fxaaRequest,
                                opened.fxaaInputSlot, current, inputs, fxaaTarget, fxaaConstants);
        if (!pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = fxaaTarget.texture;
    }

    // SMAA(53.8절 FU8)는 가장자리를 tone map 전 장면 색에서 찾고 tone map 결과를 섞는다.
    if (smaa) {
        PostStageTarget smaaTarget = display;
        if (lastStage != PostChainStage::Smaa) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostSmaaLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            smaaTarget = ldr.Value();
            outputs.smaaLdr = smaaTarget.texture;
        }

        SmaaInputs smaaInputs;
        smaaInputs.sceneColor = chain.sceneColor;
        smaaInputs.sceneRectMin = chain.viewRectMin;
        smaaInputs.color = current;
        smaaInputs.size = chain.renderSize;
        smaaInputs.area = chain.smaaArea;
        smaaInputs.settings = settings.smaa;
        smaaInputs.swapChain = smaaTarget.display ? chain.swapChain : graphics::SwapChainHandle{};
        smaaInputs.outputTexture = smaaTarget.display ? chain.outputTexture : smaaTarget.texture;
        smaaInputs.outputFormat = smaaTarget.format;
        smaaInputs.outputMin = smaaTarget.min;
        smaaInputs.load = smaaTarget.load;
        smaaInputs.clear = chain.clear;
        smaaInputs.linearOutput = smaaTarget.display;
        smaaInputs.propagateAlpha = propagateAlpha;
        smaaInputs.invertAlpha = invertAlpha && lastStage == PostChainStage::Smaa;
        auto added = AddSmaaPasses(graph, cache, opened.smaa, smaaInputs);
        if (!added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }

        outputs.smaa = added.Value();
        current = smaaTarget.texture;
    }

    if (afterTonemapping) {
        const PostMaterialRect rect{IntVec2(0, 0), chain.renderSize, chain.renderSize};
        PostMaterialStage stage;
        stage.location = material::BlendableLocation::SceneColorAfterTonemapping;
        stage.inputs[0] = PostMaterialImage{current, rect};
        stage.inputs[2] = sceneColorImage();
        stage.inputs[3] = PostMaterialImage{tonemapTarget.texture, rect};
        stage.exposure = outputs.exposure;
        stage.format = ldrFormat;
        auto drawn = materials->AddPasses(stage);
        if (!drawn) {
            return Result<PostChainOutputs>::Failure(drawn.Error());
        }

        current = drawn.Value().image.texture;
    }

    // mini font는 사슬(view)마다 한 번 올려 가시화 단들이 같이 쓴다(51.4.5절 PP1e1·개정 539).
    const bool overview =
        visualize && ClampLocalExposureVisualizationMode(chain.localExposureVisualizationMode) ==
                         LocalExposureVisualizationMode::Overview;
    GraphTexture miniFont{};
    if (visualizeHdr || visualizeDof || visualizeColorGrading || visualizeMotionBlur ||
        visualizeReprojection || visualizePolyte || visualizeVirtualShadow || visualizeLayers ||
        overview || labelsSuperResolution || overlaysText) {
        auto font = AddMiniFontTexture(graph);
        if (!font) {
            return Result<PostChainOutputs>::Failure(font.Error());
        }

        miniFont = font.Value();
    }

    // 가시화 중간에 글자 줄을 얹어 그 단의 출력에 쓴다(UE AddDrawCanvasPass "Overlay").
    const auto addLabels = [&](GraphTexture input, const PostStageTarget& target,
                               const PostCanvasText& labels, bool invert) noexcept {
        PostCanvasPassInputs pass;
        pass.input = input;
        pass.size = chain.renderSize;
        pass.output = target.display ? chain.outputTexture : target.texture;
        pass.swapChain = target.display ? chain.swapChain : graphics::SwapChainHandle{};
        pass.outputMin = target.min;
        pass.displayOutput = target.display;
        pass.displaySettings = output;
        pass.load = target.load;
        pass.clear = chain.clear;
        pass.alphaPropagate = propagateAlpha;
        pass.alphaInvert = invert;
        pass.miniFont = miniFont;
        return AddPostCanvasTextPass(graph, cache, opened, pass, labels);
    };

    // Polyte 시각화(Docs/Design/Polyte 6.5절 — UE AddPass NaniteVisualization)다.
    if (visualizePolyte) {
        PostStageTarget polyteTarget = display;
        if (lastStage != PostChainStage::VisualizePolyte) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizePolyteLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            polyteTarget = ldr.Value();
            outputs.visualizePolyteLdr = polyteTarget.texture;
        }

        auto pixels =
            CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizePolytePixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        outputs.visualizePolytePixels = pixels.Value().texture;
        const PostPolyteVisualizationInputs& polyte = *chain.polyteVisualization;
        PolyteVisualizeInputs source = polyte.source;
        source.color = current;
        source.target = outputs.visualizePolytePixels;
        source.targetSize = chain.renderSize;
        source.targetFormat = ldrFormat;
        if (auto pass = polyte.pass->AddPass(*polyte.frame, source); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        PostCanvasText labels;
        (void)AddPolyteVisualizationLabels(
            labels, {source.mode, source.targetSize, source.statistics, source.fallbacks});
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizePolyte;
        if (auto pass = addLabels(outputs.visualizePolytePixels, polyteTarget, labels, invert);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = polyteTarget.texture;
    }

    // 가상 그림자 시각화(Docs/Design/VirtualShadows 13.6절)다. 화면을 읽지 않고 모두 덮는다.
    if (visualizeVirtualShadow) {
        PostStageTarget shadowTarget = display;
        if (lastStage != PostChainStage::VisualizeVirtualShadow) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat,
                                       "PostVisualizeVirtualShadowLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            shadowTarget = ldr.Value();
            outputs.visualizeVirtualShadowLdr = shadowTarget.texture;
        }

        const PostVirtualShadowVisualizationInputs& shadow = *chain.virtualShadowVisualization;
        VirtualShadowVisualizeInputs source = shadow.source;
        source.targetSize = chain.renderSize;
        auto pixels =
            AddVirtualShadowVisualizePass(graph, cache, *shadow.shaderSet, *shadow.shaders, source);
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        outputs.visualizeVirtualShadowPixels = pixels.Value();
        PostCanvasText labels;
        (void)AddVirtualShadowVisualizationLabels(labels,
                                                  {source.mode, shadow.pages, shadow.lights});
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeVirtualShadow;
        if (auto pass =
                addLabels(outputs.visualizeVirtualShadowPixels, shadowTarget, labels, invert);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = shadowTarget.texture;
    }

    // 표면 저장 시각화(Docs/Design/LayeredSurface 13장)다.
    if (visualizeLayers) {
        PostStageTarget layersTarget = display;
        if (lastStage != PostChainStage::VisualizeLayers) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeLayersLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            layersTarget = ldr.Value();
            outputs.visualizeLayersLdr = layersTarget.texture;
        }

        auto pixels =
            CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeLayersPixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        outputs.visualizeLayersPixels = pixels.Value().texture;
        const PostLayeredVisualizationInputs& layers = *chain.layeredVisualization;
        LayeredVisualizeInputs source = layers.source;
        source.color = current;
        source.target = outputs.visualizeLayersPixels;
        source.targetSize = chain.renderSize;
        source.targetFormat = ldrFormat;
        source.font = miniFont;
        if (auto pass = layers.pass->AddPass(*layers.frame, source); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        PostCanvasText labels;
        (void)AddLayeredVisualizationLabels(labels, source.mode, source.targetSize, source.storage);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeLayers;
        if (auto pass = addLabels(outputs.visualizeLayersPixels, layersTarget, labels, invert);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = layersTarget.texture;
    }

    // super resolution 가시화(54.9절 TS5d)는 업스케일러가 이미 그렸고 여기서는 이름만 쓴다.
    if (labelsSuperResolution) {
        PostStageTarget labelTarget = display;
        if (lastStage != PostChainStage::VisualizeSuperResolution) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat,
                                       "PostVisualizeSuperResolutionLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            labelTarget = ldr.Value();
            outputs.visualizeSuperResolutionLdr = labelTarget.texture;
        }

        PostCanvasText labels;
        (void)AddSuperResolutionOverviewLabels(labels, chain.renderSize, settings.superResolution);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeSuperResolution;
        if (auto pass = addLabels(current, labelTarget, labels, invert); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = labelTarget.texture;
    }

    VisualizeMotionSource motionSource;
    if (motionView != nullptr) {
        motionSource.depth = motionView->depth;
        motionSource.velocity = motionView->velocity;
        motionSource.rectMin = inputs.viewRectMin;
        motionSource.rectSize = inputs.renderSize;
        motionSource.clipToPrevClip = motionView->clipToPrevClip;
        motionSource.orthographic = motionView->orthographic;
    }

    // motion blur 가시화(51.6.8절 PP3d — UE PostProcessing.cpp:1687 AddVisualizeMotionBlurPass)다.
    if (visualizeMotionBlur) {
        PostStageTarget motionTarget = display;
        if (lastStage != PostChainStage::VisualizeMotionBlur) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeMotionBlurLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            motionTarget = ldr.Value();
            outputs.visualizeMotionBlurLdr = motionTarget.texture;
        }

        auto pixels =
            CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeMotionBlurPixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        outputs.visualizeMotionBlurPixels = pixels.Value().texture;
        if (auto pass = AddVisualizeMotionBlurPass(
                graph, cache, opened.visualizeMotion, motionSource, *motionView->motionBlur,
                outputs.visualizeMotionBlurPixels, chain.renderSize, ldrFormat);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        PostCanvasText labels;
        (void)AddVisualizeMotionBlurLabels(labels, *motionView->motionBlur);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeMotionBlur;
        if (auto pass = addLabels(outputs.visualizeMotionBlurPixels, motionTarget, labels, invert);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = motionTarget.texture;
    }

    // DOF 가시화(51.5.11절 PP2f — UE PostProcessing.cpp:1697 AddVisualizeDOFPass)도 HDR 가시화처럼
    // PS 중간과 canvas 글자 pass 둘이다. 깊이는 TAA 앞 view 사각형이다.
    if (visualizeDof) {
        PostStageTarget dofTarget = display;
        if (lastStage != PostChainStage::VisualizeDepthOfField) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeDepthOfFieldLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            dofTarget = ldr.Value();
            outputs.visualizeDepthOfFieldLdr = dofTarget.texture;
        }

        auto pixels =
            CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeDepthOfFieldPixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        VisualizeDepthOfFieldPassInputs dofInputs;
        dofInputs.visualization = chain.depthOfFieldVisualization;
        dofInputs.color = current;
        dofInputs.depth = chain.sceneDepth;
        dofInputs.depthMin = inputs.viewRectMin;
        dofInputs.depthSize = inputs.renderSize;
        dofInputs.output = pixels.Value().texture;
        dofInputs.format = ldrFormat;
        dofInputs.size = chain.renderSize;
        if (auto pass =
                AddVisualizeDepthOfFieldPass(graph, cache, opened.visualizeDepthOfField, dofInputs);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        outputs.visualizeDepthOfFieldPixels = dofInputs.output;
        PostCanvasText labels;
        (void)AddVisualizeDepthOfFieldLabels(labels, *chain.depthOfFieldVisualization);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeDepthOfField;
        if (auto pass = addLabels(dofInputs.output, dofTarget, labels, invert); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = dofTarget.texture;
    }

    // 색 보정 가시화(51.8.7절 PP5b)다. UE는 DOF 가시화 뒤 콜백으로 넣는다.
    if (visualizeColorGrading) {
        PostStageTarget scopeTarget = display;
        if (lastStage != PostChainStage::VisualizeColorGrading) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeColorGradingLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            scopeTarget = ldr.Value();
            outputs.visualizeColorGradingLdr = scopeTarget.texture;
        }

        ColorScopeInputs scopeInputs;
        scopeInputs.layout = MakeColorScopeLayout(chain.renderSize);
        scopeInputs.color = current;
        auto scopes = AddColorScopePasses(graph, cache, opened.visualizeColorGrading, scopeInputs);
        if (!scopes) {
            return Result<PostChainOutputs>::Failure(scopes.Error());
        }

        outputs.visualizeColorGradingPixels = scopes.Value().color;
        PostCanvasText labels;
        (void)AddColorScopeLabels(labels, scopeInputs.layout);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeColorGrading;
        if (auto pass = addLabels(scopes.Value().color, scopeTarget, labels, invert); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = scopeTarget.texture;
    }

    // HDR 가시화(51.4.5절 PP1e3 — UE PostProcessing.cpp:2055 AddVisualizeHDRPass): PS가 LDR 중간에
    // 그리고 canvas 글자 pass(UE AddDrawCanvasPass "Overlay")가 그것을 단 출력에 복사하며 글자를
    // 얹는다.
    if (visualizeHdr) {
        PostStageTarget hdrTarget = display;
        if (lastStage != PostChainStage::VisualizeHdr) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeHdrLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            hdrTarget = ldr.Value();
            outputs.visualizeHdrLdr = hdrTarget.texture;
        }

        auto pixels = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeHdrPixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        PostStageTarget pixelsTarget = pixels.Value();
        pixelsTarget.load = GraphLoadAction::DontCare;
        VisualizeHdrConstants hdrConstants{};
        // illuminance 노출 view의 방식 2는 illuminance 텍스처를 본다(51.4.6절 PP1f4 — 크기 0은 쓰지
        // 않음, 음수는 텍스처 없음).
        const bool illuminanceTexture = illuminanceExposure && !inputs.exposureIlluminance.IsNull();
        GraphTexture hdrIlluminance = inputs.exposureIlluminance;
        if (!illuminanceTexture) {
            auto empty =
                AddEmptyTexture(graph, 1, PostHistogramFormat, "PostVisualizeHdrIlluminanceEmpty");
            if (!empty) {
                return Result<PostChainOutputs>::Failure(empty.Error());
            }

            hdrIlluminance = empty.Value();
        }

        const float illuminanceWidth = illuminanceTexture
                                           ? static_cast<float>(illuminanceRect.size.x)
                                           : (illuminanceExposure ? -1.0f : 0.0f);
        const float illuminanceHeight = illuminanceTexture
                                            ? static_cast<float>(illuminanceRect.size.y)
                                            : (illuminanceExposure ? -1.0f : 0.0f);
        hdrConstants.area = {illuminanceRect.min.x, illuminanceRect.min.y,
                             chain.eyeAdaptationVisualizeDebugType, chain.illuminanceMeter ? 1 : 0};
        hdrConstants.target = {width, height, oneOverPreExposure, chain.visualizeLuminanceScale};
        hdrConstants.scene = {chain.viewRectMin.x, chain.viewRectMin.y, chain.renderSize.x,
                              chain.renderSize.y};
        hdrConstants.extents = {static_cast<float>(chain.sceneColorExtent.x),
                                static_cast<float>(chain.sceneColorExtent.y), illuminanceWidth,
                                illuminanceHeight};
        hdrConstants.histogram = {static_cast<float>(parameters.histogramScale),
                                  static_cast<float>(parameters.histogramBias),
                                  static_cast<float>(parameters.lowPercent),
                                  static_cast<float>(parameters.highPercent)};
        hdrConstants.luminance = {static_cast<float>(parameters.luminanceMin),
                                  static_cast<float>(parameters.luminanceMax),
                                  static_cast<float>(parameters.minAverageLuminance),
                                  static_cast<float>(parameters.maxAverageLuminance)};
        hdrConstants.film = {settings.filmSlope, settings.filmToe, settings.filmShoulder,
                             settings.filmBlackClip};
        hdrConstants.tone = {settings.filmWhiteClip, exposureWeights.x, exposureWeights.y,
                             exposureWeights.z};
        const GraphTexture hdrReads[] = {current,          chain.sceneColor,
                                         outputs.exposure, outputs.visualizeHdrHistogram,
                                         miniFont,         hdrIlluminance};
        const uint32 hdrSlots[] = {
            opened.visualizeHdrLdrSlot,      opened.visualizeHdrSceneSlot,
            opened.visualizeHdrExposureSlot, opened.visualizeHdrHistogramSlot,
            opened.visualizeHdrFontSlot,     opened.visualizeHdrIlluminanceSlot};
        static_assert(sizeof(hdrReads) / sizeof(hdrReads[0]) ==
                      sizeof(hdrSlots) / sizeof(hdrSlots[0]));
        GraphPassAccesses hdrAccesses(graph);
        for (const GraphTexture read : hdrReads) {
            hdrAccesses.Texture(read, graphics::ResourceAccess::SrvGraphics);
        }

        AddStageTarget(hdrAccesses, inputs, pixelsTarget);
        const graphics::Viewport hdrViewport = StageViewport(pixelsTarget);
        const graphics::ScissorRect hdrScissor = StageScissor(pixelsTarget);
        auto hdrPass = graph.AddFullscreenPass(
            VisualizeHdrPassName, GraphPassFlags::None, hdrAccesses, cache,
            WithColorFormat(opened.visualizeHdrRequest, pixelsTarget.format),
            [=](GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport(hdrViewport);
                commands.SetScissor(hdrScissor);
                for (uint32 index = 0; index < sizeof(hdrSlots) / sizeof(hdrSlots[0]); ++index) {
                    commands.SetTexture(graphics::ShaderStage::Pixel, hdrSlots[index],
                                        pass.Texture(hdrReads[index]));
                }

                if (!commands.SetDrawConstants(graphics::DrawConstantBytes(hdrConstants))) {
                    Log::Error(LogRenderer,
                               "Renderer HDR visualization constants could not be set");
                }
            });
        if (!hdrPass) {
            return Result<PostChainOutputs>::Failure(hdrPass.Error());
        }

        outputs.visualizeHdrPixels = pixelsTarget.texture;
        VisualizeHdrLabelInputs labelInputs;
        labelInputs.settings = &settings;
        labelInputs.eye = &parameters;
        labelInputs.lastAverageSceneLuminance = chain.lastAverageSceneLuminance;
        labelInputs.extendLuminanceRange = inputs.eyeAdaptation.extendLuminanceRange;
        labelInputs.preExposure = chain.preExposure;
        labelInputs.illuminanceMeter = chain.illuminanceMeter;
        PostCanvasText labels;
        (void)AddVisualizeHdrLabels(labels, chain.renderSize, labelInputs);
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeHdr;
        if (auto pass = addLabels(pixelsTarget.texture, hdrTarget, labels, invert); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = hdrTarget.texture;
    }

    // 지역 노출 가시화(51.4.5절 PP1e2 — UE PostProcessing.cpp:2069, PrimaryUpscale 앞).
    if (visualize) {
        PostStageTarget visualizeTarget = display;
        if (lastStage != PostChainStage::VisualizeLocalExposure) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            visualizeTarget = ldr.Value();
            outputs.visualizeLdr = visualizeTarget.texture;
        }

        VisualizeLocalExposureStep step;
        step.hdr = chain.sceneColor;
        step.hdrMin = chain.viewRectMin;
        step.hdrSize = chain.renderSize;
        step.hdrExtent = chain.sceneColorExtent;
        step.ldr = current;
        step.renderSize = chain.renderSize;
        step.exposure = outputs.exposure;
        step.reads = local.enabled ? localReads : emptyLocal;
        step.oneOverPreExposure = oneOverPreExposure;
        if (local.fusion) {
            step.fusion = outputs.exposureFusion;
            step.exposures = outputs.exposureFusionExposures;
            step.weights = outputs.exposureFusionWeights;
        } else {
            // fusion 자리는 tone map이 묶은 빈 2D(Fusion이 아니면 늘 빈 것)를 같이 쓴다.
            step.fusion = fusionTexture;
            GraphTexture* const empties[] = {&step.exposures, &step.weights};
            const char* const names[] = {"VisualizeExposuresEmpty", "VisualizeWeightsEmpty"};
            for (uint32 index = 0; index < 2; ++index) {
                auto empty = AddEmptyTexture(graph, 1, PostBloomFormat, names[index]);
                if (!empty) {
                    return Result<PostChainOutputs>::Failure(empty.Error());
                }

                *empties[index] = empty.Value();
            }
        }

        // UE는 Fusion에도 FLocalExposureParameters 전체를 넘긴다 — 방식과 상관없이 모든 칸을
        // 채운다.
        step.block.localExposureContrast = {static_cast<float>(local.highlightContrast),
                                            static_cast<float>(local.shadowContrast),
                                            static_cast<float>(local.detailStrength),
                                            static_cast<float>(local.blurredLuminanceBlend)};
        step.block.localExposureMiddle = {
            static_cast<float>(local.middleGreyCompensation),
            static_cast<float>(local.gridUvScale[0]), static_cast<float>(local.gridUvScale[1]),
            local.fusion ? LocalExposureBlockFusion : LocalExposureBlockBilateral};
        step.block.localExposureThreshold = {
            static_cast<float>(local.highlightThreshold), static_cast<float>(local.shadowThreshold),
            static_cast<float>(local.highlightThresholdRangeInverse),
            static_cast<float>(local.shadowThresholdRangeInverse)};
        step.block.localExposureGrid = {static_cast<uint32>(local.gridTiles.x),
                                        static_cast<uint32>(local.gridTiles.y),
                                        static_cast<uint32>(outputs.blurredLogLuminanceSize.x),
                                        static_cast<uint32>(outputs.blurredLogLuminanceSize.y)};
        step.block.localExposureHistogram = {static_cast<float>(parameters.histogramScale),
                                             static_cast<float>(parameters.histogramBias),
                                             static_cast<float>(parameters.luminanceMin), 0.0f};
        step.block.localExposureWeights = exposureWeights;
        const bool visualizeInvert =
            invertAlpha && lastStage == PostChainStage::VisualizeLocalExposure;
        const LocalExposureVisualizationMode mode =
            ClampLocalExposureVisualizationMode(chain.localExposureVisualizationMode);
        if (mode != LocalExposureVisualizationMode::Overview) {
            if (auto pass =
                    AddVisualizeLocalExposureDraw(graph, cache, opened, inputs, step, mode,
                                                  visualizeTarget, visualizeInvert ? 0.0f : 1.0f);
                !pass) {
                return Result<PostChainOutputs>::Failure(pass.Error());
            }
        } else {
            // Overview(UE bIsOverviewVisualize): 칸마다 ⌈render ÷ 4⌉ 텍스처에 그리고, LDR을 중간에
            // 복사한 뒤(UE AddDrawTexturePass — 빈 canvas pass) 칸을 섞고, 이름 글자 canvas pass가
            // 중간을 가시화 출력에 복사한다.
            LocalExposureOverviewTile tiles[LocalExposureOverviewMaxTiles];
            const uint32 count =
                LocalExposureOverviewTiles(local.fusion, Span<LocalExposureOverviewTile>(tiles));
            const IntVec2 tileTextureSize = LocalExposureOverviewTileTextureSize(chain.renderSize);
            for (uint32 index = 0; index < count; ++index) {
                auto tile = CreateLdrTarget(graph, tileTextureSize, ldrFormat,
                                            "PostVisualizeLocalExposureTile");
                if (!tile) {
                    return Result<PostChainOutputs>::Failure(tile.Error());
                }

                PostStageTarget tileTarget = tile.Value();
                tileTarget.load = GraphLoadAction::DontCare;
                if (auto pass = AddVisualizeLocalExposureDraw(graph, cache, opened, inputs, step,
                                                              tiles[index].mode, tileTarget, 1.0f);
                    !pass) {
                    return Result<PostChainOutputs>::Failure(pass.Error());
                }

                outputs.visualizeTiles[index] = tileTarget.texture;
            }

            outputs.visualizeTileCount = count;
            auto overviewTarget =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeOverview");
            if (!overviewTarget) {
                return Result<PostChainOutputs>::Failure(overviewTarget.Error());
            }

            const GraphTexture overviewTexture = overviewTarget.Value().texture;
            PostCanvasText labels;
            PostCanvasPassInputs copy;
            copy.input = current;
            copy.size = chain.renderSize;
            copy.output = overviewTexture;
            copy.displaySettings = output;
            copy.load = GraphLoadAction::DontCare;
            copy.alphaPropagate = true;
            copy.miniFont = miniFont;
            if (auto pass = AddPostCanvasTextPass(graph, cache, opened, copy, labels); !pass) {
                return Result<PostChainOutputs>::Failure(pass.Error());
            }

            const IntVec2 tileSize = VisualizeBufferTileSize(chain.renderSize);
            if (tileSize.x > 0 && tileSize.y > 0) {
                for (uint32 index = 0; index < count; ++index) {
                    const int32 slot = static_cast<int32>(tiles[index].index);
                    const IntVec2 tileMin((slot % VisualizeBufferTilesPerSide) * tileSize.x,
                                          (slot / VisualizeBufferTilesPerSide) * tileSize.y);
                    if (auto pass = AddVisualizeBufferTile(
                            graph, cache, opened, outputs.visualizeTiles[index], tileTextureSize,
                            overviewTexture, ldrFormat, tileMin, tileSize);
                        !pass) {
                        return Result<PostChainOutputs>::Failure(pass.Error());
                    }
                }
            }

            outputs.visualizeOverview = overviewTexture;
            (void)AddLocalExposureOverviewLabels(labels, chain.renderSize, local);
            if (auto pass = addLabels(overviewTexture, visualizeTarget, labels, visualizeInvert);
                !pass) {
                return Result<PostChainOutputs>::Failure(pass.Error());
            }
        }

        current = visualizeTarget.texture;
    }

    // 이전 프레임 재투영 가시화(51.6.8절 PP3e — UE PostProcessing.cpp:2111)다. 글자가 없어 canvas
    // pass는 복사만 한다.
    if (visualizeReprojection) {
        PostStageTarget reprojectionTarget = display;
        if (lastStage != PostChainStage::VisualizeReprojection) {
            auto ldr =
                CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeReprojectionLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            reprojectionTarget = ldr.Value();
            outputs.visualizeReprojectionLdr = reprojectionTarget.texture;
        }

        auto pixels =
            CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostVisualizeReprojectionPixels");
        if (!pixels) {
            return Result<PostChainOutputs>::Failure(pixels.Error());
        }

        outputs.visualizeReprojectionPixels = pixels.Value().texture;
        outputs.reprojectionColor = current;
        outputs.reprojectionColorSize = chain.renderSize;
        const bool hasPrevious = !motionView->previousColor.IsNull();
        VisualizeReprojectionInputs reprojectionInputs;
        reprojectionInputs.color = current;
        reprojectionInputs.previous = hasPrevious ? motionView->previousColor : current;
        reprojectionInputs.previousSize =
            hasPrevious ? motionView->previousColorSize : chain.renderSize;
        if (auto pass = AddVisualizeReprojectionPass(
                graph, cache, opened.visualizeMotion, motionSource, reprojectionInputs,
                outputs.visualizeReprojectionPixels, chain.renderSize, ldrFormat);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        const PostCanvasText labels;
        const bool invert = invertAlpha && lastStage == PostChainStage::VisualizeReprojection;
        if (auto pass =
                addLabels(outputs.visualizeReprojectionPixels, reprojectionTarget, labels, invert);
            !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = reprojectionTarget.texture;
    }

    // 렌더 통계의 글자(Docs/Design/VirtualTexture 9.1.5절)다. 가시화 위에도 얹는다.
    if (overlaysText) {
        PostStageTarget textTarget = display;
        if (lastStage != PostChainStage::OverlayText) {
            auto ldr = CreateLdrTarget(graph, chain.renderSize, ldrFormat, "PostOverlayTextLdr");
            if (!ldr) {
                return Result<PostChainOutputs>::Failure(ldr.Error());
            }

            textTarget = ldr.Value();
            outputs.overlayTextLdr = textTarget.texture;
        }

        const bool invert = invertAlpha && lastStage == PostChainStage::OverlayText;
        if (auto pass = addLabels(current, textTarget, *chain.overlayText, invert); !pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }

        current = textTarget.texture;
    }

    if (upscale) {
        // 내장 spatial(29.8절 — UE AddDefaultUpscalePass)이 출력 사각형에 쓴다.
        SpatialUpscaler upscaler(
            WithColorFormat(opened.upscaleRequest, display.format), opened.upscaleInputSlot,
            resized ? settings.upscaleMethod : UpscaleMethod::Nearest, settings.upscaleSoftness,
            resized ? settings.upscaleSharpening : 0.0f);
        UpscaleInputs upscaleInputs;
        upscaleInputs.color = current;
        upscaleInputs.renderSize = chain.renderSize;
        upscaleInputs.swapChain = chain.swapChain;
        upscaleInputs.outputTexture = chain.outputTexture;
        upscaleInputs.outputRectMin = chain.outputRectMin;
        upscaleInputs.outputSize = outputSize;
        upscaleInputs.clearOutput = chain.clearOutput;
        upscaleInputs.clear = chain.clear;
        upscaleInputs.propagateAlpha = propagateAlpha;
        upscaleInputs.invertAlpha = invertAlpha;
        auto pass = upscaler.AddPasses(graph, cache, upscaleInputs);
        if (!pass) {
            return Result<PostChainOutputs>::Failure(pass.Error());
        }
    }

    return Result<PostChainOutputs>::Success(outputs);
}

Result<GraphTexture> AddMiniFontTexture(RenderGraph& graph) noexcept {
    uint8 texels[MiniFontTextureWidth * MiniFontCharacterSize];
    (void)BuildMiniFontTexels(Span<uint8>(texels, sizeof(texels)));
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(MiniFontTextureWidth);
    desc.height = static_cast<uint32>(MiniFontCharacterSize);
    desc.format = MiniFontFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "PostMiniFont");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0, Span<const uint8>(texels, sizeof(texels)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<void> AddPostCanvasTextPass(RenderGraph& graph, PipelineCache& cache,
                                   const PostChainShaders& opened,
                                   const PostCanvasPassInputs& inputs,
                                   const PostCanvasText& canvas) noexcept {
    if (!opened.ready) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (inputs.input.IsNull() || (inputs.output.IsNull() && inputs.swapChain.IsNull()) ||
        inputs.miniFont.IsNull() || inputs.size.x <= 0 || inputs.size.y <= 0) {
        Log::Error(LogRenderer,
                   "Renderer post canvas text pass has no input, output, font or size");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 줄 표(RGBA32Float 줄 수 × 2 — 행 0 (x, y, 문자 시작, 길이), 행 1 선형 색)와 문자 표(R8Unorm
    // PostCanvasCharsWidth 폭, 행 우선 — ASCII)다. 줄이 없으면 1 × 1 빈 표다.
    const Span<const PostCanvasLine> lines = canvas.Lines();
    const Span<const uint8> chars = canvas.Chars();
    const uint32 lineWidth = lines.Size() > 0 ? static_cast<uint32>(lines.Size()) : 1u;
    float lineTexels[PostCanvasMaxLines * 2 * 4] = {};
    for (usize index = 0; index < lines.Size(); ++index) {
        const PostCanvasLine& line = lines[index];
        float* placement = lineTexels + index * 4;
        placement[0] = static_cast<float>(line.x);
        placement[1] = static_cast<float>(line.y);
        placement[2] = static_cast<float>(line.first);
        placement[3] = static_cast<float>(line.count);
        float* color = lineTexels + (lineWidth + index) * 4;
        color[0] = line.color.r;
        color[1] = line.color.g;
        color[2] = line.color.b;
        color[3] = line.color.a;
    }

    const uint32 charRows =
        chars.Size() > 0
            ? static_cast<uint32>((chars.Size() + PostCanvasCharsWidth - 1) / PostCanvasCharsWidth)
            : 1u;
    uint8 charTexels[PostCanvasMaxChars + PostCanvasCharsWidth] = {};
    for (usize index = 0; index < chars.Size(); ++index) {
        charTexels[index] = chars[index];
    }

    graphics::TextureDesc lineDesc;
    lineDesc.width = lineWidth;
    lineDesc.height = 2;
    lineDesc.format = PostCanvasLinesFormat;
    lineDesc.usage = graphics::TextureUsage::Sampled;
    auto lineTexture = graph.CreateTexture(lineDesc, "PostCanvasLines");
    graphics::TextureDesc charDesc;
    charDesc.width = PostCanvasCharsWidth;
    charDesc.height = charRows;
    charDesc.format = PostCanvasCharsFormat;
    charDesc.usage = graphics::TextureUsage::Sampled;
    auto charTexture = graph.CreateTexture(charDesc, "PostCanvasChars");
    if (!lineTexture || !charTexture) {
        return Result<void>::Failure(!lineTexture ? lineTexture.Error() : charTexture.Error());
    }

    const usize lineBytes = static_cast<usize>(lineWidth) * 2 * 4 * sizeof(float);
    const usize charBytes = static_cast<usize>(PostCanvasCharsWidth) * charRows;
    if (auto uploaded = graph.UploadTexture(
            lineTexture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(lineTexels), lineBytes));
        !uploaded) {
        return uploaded;
    }

    if (auto uploaded =
            graph.UploadTexture(charTexture.Value(), 0, Span<const uint8>(charTexels, charBytes));
        !uploaded) {
        return uploaded;
    }

    PostCanvasTextConstants constants{};
    constants.area = {inputs.outputMin.x, inputs.outputMin.y, static_cast<int32>(lines.Size()),
                      inputs.displayOutput ? 1 : 0};
    constants.sizes = {inputs.size.x, inputs.size.y, static_cast<int32>(PostCanvasCharsWidth), 0};
    constants.alpha = {inputs.alphaPropagate ? 1 : 0, inputs.alphaInvert ? 1 : 0, 0, 0};

    const GraphTexture input = inputs.input;
    const GraphTexture font = inputs.miniFont;
    const GraphTexture lineTable = lineTexture.Value();
    const GraphTexture charTable = charTexture.Value();
    GraphPassAccesses accesses(graph);
    accesses.Texture(input, graphics::ResourceAccess::SrvGraphics);
    accesses.Texture(font, graphics::ResourceAccess::SrvGraphics);
    accesses.Texture(lineTable, graphics::ResourceAccess::SrvGraphics);
    accesses.Texture(charTable, graphics::ResourceAccess::SrvGraphics);
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, inputs.load, inputs.clear);
    } else {
        GraphColorTarget color;
        color.texture = inputs.output;
        color.load = inputs.load;
        color.clear = inputs.clear;
        accesses.ColorTarget(color);
    }

    PostStageTarget target;
    target.min = inputs.outputMin;
    target.size = inputs.size;
    const graphics::Viewport viewport = StageViewport(target);
    const graphics::ScissorRect scissor = StageScissor(target);
    const uint32 inputSlot = opened.canvasInputSlot;
    const uint32 fontSlot = opened.canvasFontSlot;
    const uint32 linesSlot = opened.canvasLinesSlot;
    const uint32 charsSlot = opened.canvasCharsSlot;
    auto added = graph.AddFullscreenPass(
        PostCanvasTextPassName, GraphPassFlags::None, accesses, cache,
        WithColorFormat(opened.canvasRequest,
                        inputs.displayOutput ? DisplayOutputFormat(inputs.displaySettings)
                                             : IntermediateOutputFormat(inputs.displaySettings)),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, inputSlot, pass.Texture(input));
            commands.SetTexture(graphics::ShaderStage::Pixel, fontSlot, pass.Texture(font));
            commands.SetTexture(graphics::ShaderStage::Pixel, linesSlot, pass.Texture(lineTable));
            commands.SetTexture(graphics::ShaderStage::Pixel, charsSlot, pass.Texture(charTable));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer post canvas text constants could not be set");
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::render
