#include <Renderer/PostChainGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/PostExposure.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// 후처리 사슬 1차(histogram·노출·CombineLUT·tone map)다(Docs/Design/Renderer 29장 RS6a).
namespace rocks::render {

namespace {

TraceScopeName PostHistogramPassName("Renderer.PostHistogram");
TraceScopeName PostEmptyPassName("Renderer.PostEmpty");
TraceScopeName EyeAdaptationPassName("Renderer.EyeAdaptation");
TraceScopeName CombineLutPassName("Renderer.CombineLut");
TraceScopeName PostTonemapPassName("Renderer.PostTonemap");

// compute 하나의 dispatch 기록이다(pass 람다가 값으로 잡는다). 읽기 텍스처는 slot 둘까지다.
template <class Constants>
struct PostComputeDispatch {
    graphics::PipelineHandle pipeline;
    uint32 readSlots[2] = {0, 0};
    GraphTexture reads[2]{};
    uint32 readCount = 0;
    GraphTextureView target;
    Constants constants;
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

// 쓰지 않을 입력 자리의 텍스처를 쓰기 상태로 연다(셰이더는 읽지 않는다 — 28.5절 빈 AP 볼륨과 같은
// 규칙).
Result<GraphTexture> AddEmptyTexture(RenderGraph& graph, uint32 width, graphics::PixelFormat format,
                                     const char* name) noexcept {
    auto texture =
        CreatePostTexture(graph, graphics::TextureDimension::Texture2D, width, 1, 1, format, name);
    if (!texture) {
        return texture;
    }

    auto write = WriteView(graph, texture.Value());
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(PostEmptyPassName, GraphPassKind::Compute, GraphPassFlags::None,
                               accesses, [](GraphPassContext&) noexcept {});
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return texture;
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

Result<graphics::PipelineHandle> OpenCompute(ShaderSet& shaders, PipelineCache& cache,
                                             shader::ShaderTypeName type, const char* target,
                                             uint32 constantBytes, uint32& entryOut) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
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
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer post {Type} pipeline could not be created: {Error}",
                   type.name, ErrorCodeName(pipeline.Error()));
        return pipeline;
    }

    entryOut = entry.Value();
    return pipeline;
}

} // namespace

Result<void> OpenPostChain(ShaderSet& shaders, PipelineCache& cache,
                           PostChainShaders& out) noexcept {
    out = PostChainShaders{};
    uint32 histogramEntry = 0;
    uint32 eyeEntry = 0;
    uint32 lutEntry = 0;
    auto histogram = OpenCompute(shaders, cache, PostHistogramComputeType, PostHistogramTargetName,
                                 sizeof(PostHistogramConstants), histogramEntry);
    if (!histogram) {
        return Result<void>::Failure(histogram.Error());
    }

    auto eye = OpenCompute(shaders, cache, EyeAdaptationComputeType, EyeAdaptationTargetName,
                           sizeof(EyeAdaptationConstants), eyeEntry);
    if (!eye) {
        return Result<void>::Failure(eye.Error());
    }

    auto lut = OpenCompute(shaders, cache, CombineLutComputeType, CombineLutTargetName,
                           sizeof(CombineLutConstants), lutEntry);
    if (!lut) {
        return Result<void>::Failure(lut.Error());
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

    auto histogramScene = FindSlot(shaders, histogramEntry, PostSceneColorName, "PostHistogram");
    auto eyeHistogram = FindSlot(shaders, eyeEntry, EyeAdaptationHistogramName, "EyeAdaptation");
    auto eyePrevious = FindSlot(shaders, eyeEntry, EyeAdaptationPreviousName, "EyeAdaptation");
    auto tonemapScene = FindSlot(shaders, tonemap.Value(), PostSceneColorName, "PostTonemap");
    auto tonemapExposure = FindSlot(shaders, tonemap.Value(), PostExposureName, "PostTonemap");
    auto tonemapLut = FindSlot(shaders, tonemap.Value(), PostCombinedLutName, "PostTonemap");
    const Result<uint32>* slots[] = {&histogramScene, &eyeHistogram,    &eyePrevious,
                                     &tonemapScene,   &tonemapExposure, &tonemapLut};
    for (const Result<uint32>* slot : slots) {
        if (!*slot) {
            return Result<void>::Failure(slot->Error());
        }
    }

    out.histogram = histogram.Value();
    out.eyeAdaptation = eye.Value();
    out.combineLut = lut.Value();
    out.tonemapRequest = request.Value();
    out.tonemapRequest.state.drawConstantBytes = sizeof(PostTonemapConstants);
    out.histogramSceneColorSlot = histogramScene.Value();
    out.eyeHistogramSlot = eyeHistogram.Value();
    out.eyePreviousSlot = eyePrevious.Value();
    out.tonemapSceneColorSlot = tonemapScene.Value();
    out.tonemapExposureSlot = tonemapExposure.Value();
    out.tonemapLutSlot = tonemapLut.Value();
    out.ready = true;
    return Result<void>::Success();
}

Result<PostChainOutputs> AddPostChainPasses(RenderGraph& graph, PipelineCache& cache,
                                            const PostChainShaders& opened,
                                            const PostChainInputs& inputs) noexcept {
    if (!opened.ready) {
        return Result<PostChainOutputs>::Failure(ErrorCode::NotReady);
    }

    if (inputs.settings == nullptr || inputs.sceneColor.IsNull() || inputs.renderSize.x <= 0 ||
        inputs.renderSize.y <= 0 || (inputs.swapChain.IsNull() && inputs.outputTexture.IsNull()) ||
        !(inputs.preExposure > 0.0f)) {
        Log::Error(LogRenderer, "Renderer post chain inputs are incomplete (settings, scene color, "
                                "size, output or pre-exposure); the view is not displayed");
        return Result<PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const PostSettings& settings = *inputs.settings;
    const EyeAdaptationParameters parameters = ComputeEyeAdaptationParameters(settings);
    const float oneOverPreExposure = 1.0f / inputs.preExposure;
    PostChainOutputs outputs;

    // histogram(PC6): 수동 노출은 읽지 않으므로 빈 행 하나다.
    const uint32 tileX = PostHistogramGroupSizeX * PostHistogramLoopSize;
    const uint32 tileY = PostHistogramGroupSizeY * PostHistogramLoopSize;
    const ComputeGroupCount histogramGroups =
        GroupCountFor(static_cast<uint32>(inputs.renderSize.x),
                      static_cast<uint32>(inputs.renderSize.y), tileX, tileY);
    if (parameters.manual) {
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
        dispatch.pipeline = opened.histogram;
        dispatch.readSlots[0] = opened.histogramSceneColorSlot;
        dispatch.reads[0] = inputs.sceneColor;
        dispatch.readCount = 1;
        dispatch.target = write.Value();
        dispatch.groups = histogramGroups;
        dispatch.what = "histogram";
        dispatch.constants.rect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                   inputs.viewRectMin.x + inputs.renderSize.x,
                                   inputs.viewRectMin.y + inputs.renderSize.y};
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.luminanceMin),
                                        oneOverPreExposure};
        const float weight = static_cast<float>(ExposureLuminanceWeight);
        dispatch.constants.weights = {weight, weight, weight,
                                      static_cast<float>(parameters.blackBucketInfluence)};
        dispatch.constants.area = {1.0f / (static_cast<float>(inputs.renderSize.x) *
                                           static_cast<float>(inputs.renderSize.y)),
                                   0.0f, 0.0f, 0.0f};
        dispatch.constants.groups = {histogramGroups.x, 0, 0, 0};
        GraphPassAccesses accesses(graph);
        accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvCompute)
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

    // 노출: 이력이 없으면 빈 1×1을 묶는다(셰이더는 읽지 않는다).
    const bool hasHistory = !inputs.previousExposure.IsNull();
    GraphTexture previous = inputs.previousExposure;
    if (!hasHistory) {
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

    {
        PostComputeDispatch<EyeAdaptationConstants> dispatch;
        dispatch.pipeline = opened.eyeAdaptation;
        dispatch.readSlots[0] = opened.eyeHistogramSlot;
        dispatch.reads[0] = outputs.histogram;
        dispatch.readSlots[1] = opened.eyePreviousSlot;
        dispatch.reads[1] = previous;
        dispatch.readCount = 2;
        dispatch.target = exposureWrite.Value();
        dispatch.groups = ComputeGroupCount{1, 1, 1};
        dispatch.what = "eye adaptation";
        const bool force = inputs.forceTarget || !hasHistory || parameters.alwaysForceTarget;
        dispatch.constants.histogram = {static_cast<float>(parameters.histogramScale),
                                        static_cast<float>(parameters.histogramBias),
                                        static_cast<float>(parameters.lowPercent),
                                        static_cast<float>(parameters.highPercent)};
        dispatch.constants.luminance = {static_cast<float>(parameters.minAverageLuminance),
                                        static_cast<float>(parameters.maxAverageLuminance),
                                        static_cast<float>(parameters.compensation),
                                        inputs.deltaTime};
        dispatch.constants.speed = {static_cast<float>(parameters.speedUp),
                                    static_cast<float>(parameters.speedDown),
                                    static_cast<float>(parameters.exponentialUpM),
                                    static_cast<float>(parameters.exponentialDownM)};
        dispatch.constants.control = {static_cast<float>(parameters.startDistance),
                                      force ? 1.0f : 0.0f, parameters.manual ? 1.0f : 0.0f,
                                      hasHistory ? 1.0f : 0.0f};
        dispatch.constants.rows = {outputs.histogramRows, 0, 0, 0};
        GraphPassAccesses accesses(graph);
        accesses.Texture(outputs.histogram, graphics::ResourceAccess::SrvCompute)
            .Texture(previous, graphics::ResourceAccess::SrvCompute)
            .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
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

    // CombineLUT.
    auto lut = CreatePostTexture(graph, graphics::TextureDimension::Texture3D, CombineLutSize,
                                 CombineLutSize, CombineLutSize, PostLutFormat, "PostCombinedLut");
    if (!lut) {
        return Result<PostChainOutputs>::Failure(lut.Error());
    }

    auto lutWrite = WriteView(graph, lut.Value());
    if (!lutWrite) {
        return Result<PostChainOutputs>::Failure(lutWrite.Error());
    }

    {
        PostComputeDispatch<CombineLutConstants> dispatch;
        dispatch.pipeline = opened.combineLut;
        dispatch.target = lutWrite.Value();
        dispatch.groups = GroupCountFor(CombineLutSize, CombineLutSize, CombineLutSize,
                                        CombineLutGroupSide, CombineLutGroupSide, 1);
        dispatch.what = "combine LUT";
        dispatch.constants.film = {settings.filmSlope, settings.filmToe, settings.filmShoulder,
                                   settings.filmBlackClip};
        dispatch.constants.filmWhite = {settings.filmWhiteClip, settings.blueCorrection,
                                        settings.expandGamut, settings.toneCurveAmount};
        dispatch.constants.lut = {static_cast<float>(CombineLutSize),
                                  1.0f / static_cast<float>(CombineLutSize - 1), 0.0f, 0.0f};
        GraphPassAccesses accesses(graph);
        accesses.TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
        if (auto added = graph.AddPass(CombineLutPassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [dispatch](GraphPassContext& pass) noexcept {
                                           ExecutePostCompute(pass, dispatch);
                                       });
            !added) {
            return Result<PostChainOutputs>::Failure(added.Error());
        }
    }

    outputs.lut = lut.Value();

    // tone map(PC8): 출력 사각형 viewport·scissor, 픽셀마다 SceneColor Load.
    PostTonemapConstants constants;
    constants.rect = {inputs.viewRectMin.x, inputs.viewRectMin.y, inputs.outputRectMin.x,
                      inputs.outputRectMin.y};
    const float width = static_cast<float>(inputs.renderSize.x);
    const float height = static_cast<float>(inputs.renderSize.y);
    const double aspect = static_cast<double>(height) / static_cast<double>(width);
    const double vignetteScale =
        platform::PlatformMath::Sqrt(2.0) / platform::PlatformMath::Sqrt(1.0 + aspect * aspect);
    constants.outputScale = {1.0f / width, 1.0f / height, settings.vignetteIntensity,
                             oneOverPreExposure};
    constants.vignette = {static_cast<float>(vignetteScale),
                          static_cast<float>(aspect * vignetteScale),
                          static_cast<float>(CombineLutSize), 0.0f};
    const GraphLoadAction load =
        inputs.clearOutput ? GraphLoadAction::Clear : GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(outputs.exposure, graphics::ResourceAccess::SrvGraphics)
        .Texture(outputs.lut, graphics::ResourceAccess::SrvGraphics);
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, load, inputs.clear);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = load;
        color.clear = inputs.clear;
        accesses.ColorTarget(color);
    }

    const graphics::Viewport viewport{static_cast<float>(inputs.outputRectMin.x),
                                      static_cast<float>(inputs.outputRectMin.y),
                                      width,
                                      height,
                                      0.0f,
                                      1.0f};
    const graphics::ScissorRect scissor{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    const GraphTexture sceneColor = inputs.sceneColor;
    const GraphTexture exposureTexture = outputs.exposure;
    const GraphTexture lutTexture = outputs.lut;
    const uint32 sceneSlot = opened.tonemapSceneColorSlot;
    const uint32 exposureSlot = opened.tonemapExposureSlot;
    const uint32 lutSlot = opened.tonemapLutSlot;
    auto added = graph.AddFullscreenPass(
        PostTonemapPassName, GraphPassFlags::None, accesses, cache, opened.tonemapRequest,
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, sceneSlot, pass.Texture(sceneColor));
            commands.SetTexture(graphics::ShaderStage::Pixel, exposureSlot,
                                pass.Texture(exposureTexture));
            commands.SetTexture(graphics::ShaderStage::Pixel, lutSlot, pass.Texture(lutTexture));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer post tone map constants could not be set");
            }
        });
    if (!added) {
        return Result<PostChainOutputs>::Failure(added.Error());
    }

    return Result<PostChainOutputs>::Success(outputs);
}

} // namespace rocks::render
