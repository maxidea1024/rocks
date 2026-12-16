#include <Renderer/VolumetricCloudGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 볼륨 구름 엔진 pass 둘이다(Docs/Design/Renderer 44.5b절 VC2).
namespace rocks::render {

namespace {

TraceScopeName VolumetricCloudDepthPassName("Renderer.VolumetricCloudDepth");
TraceScopeName VolumetricCloudComposePassName("Renderer.VolumetricCloudCompose");

// pass 람다가 값으로 잡는 기록이다.
struct VolumetricCloudEngineRecord {
    explicit VolumetricCloudEngineRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    const char* what = nullptr;
    uint32* failures = nullptr;
};

void ExecuteVolumetricCloudEngine(GraphPassContext& pass,
                                  const VolumetricCloudEngineRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!record.bindings.Apply(commands, record.slotMap) ||
        !pass.SetParameters(*record.resourceMap, record.parameters)) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — pass는 그리지 않는다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer volumetric cloud {Pass} could not bind its constants or "
                       "resources; the pass draws nothing",
                       record.what);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

graphics::Viewport VolumetricCloudViewport(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::Viewport{static_cast<float>(origin.x),
                              static_cast<float>(origin.y),
                              static_cast<float>(size.x),
                              static_cast<float>(size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect VolumetricCloudScissor(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
                                 static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
}

bool VolumetricCloudInputsUsable(const VolumetricCloudShaders& opened,
                                 const VolumetricCloudPassInputs& inputs) noexcept {
    return opened.IsOpen() && inputs.bindings != nullptr && !inputs.sceneDepth.IsNull() &&
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && inputs.traceSize.x > 0 &&
           inputs.traceSize.y > 0;
}

Result<void> OpenVolumetricCloudPixel(Allocator& allocator, ShaderSet& shaders,
                                      const SharedConstantSlotTable& slots, uint32 vertexEntry,
                                      shader::ShaderTypeName type,
                                      const shader::ShaderParameterLayout& layout, const char* what,
                                      FullscreenPixelShader& out) noexcept {
    auto pixel = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    return OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, pixel.Value(), layout,
                                     graphics::PipelineBindingNames{}, what, out);
}

} // namespace

graphics::SamplerDesc VolumetricCloudSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<void> OpenVolumetricCloud(Allocator& allocator, ShaderSet& shaders,
                                 const SharedConstantSlotTable& slots,
                                 VolumetricCloudShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer volumetric clouds need FullscreenTriangleVertex in the engine shader "
                   "set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    VolumetricCloudShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudDepthDownsamplePixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudDepthDownsampleParameters>(),
            "depth downsample", opened.depthDownsample);
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudComposePixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>(), "compose",
            opened.compose);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture>
AddVolumetricCloudDepthDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const VolumetricCloudShaders& opened,
                                      const VolumetricCloudPassInputs& inputs) noexcept {
    if (!VolumetricCloudInputsUsable(opened, inputs)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.depthDownsample.entry,
                                             VolumetricCloudHalfDepthFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud depth downsample pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.traceSize.x);
    desc.height = static_cast<uint32>(inputs.traceSize.y);
    desc.format = VolumetricCloudHalfDepthFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "VolumetricCloudHalfDepth");
    auto* parameters = graph.AllocateParameters<VolumetricCloudDepthDownsampleParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!target || parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.sceneDepth;
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::DontCare;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvGraphics);
    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = opened.depthDownsample.slotMap;
    record.resourceMap = opened.depthDownsample.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(IntVec2(), inputs.traceSize);
    record.scissor = VolumetricCloudScissor(IntVec2(), inputs.traceSize);
    record.pipeline = handle.Value();
    record.what = "depth downsample";
    record.failures = failures.Value();
    auto added = graph.AddPass(
        VolumetricCloudDepthPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(target.Value());
}

Result<void> AddVolumetricCloudComposePass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const VolumetricCloudShaders& opened,
                                           const VolumetricCloudPassInputs& inputs,
                                           GraphTexture cloudColor,
                                           GraphTexture cloudDepth) noexcept {
    if (!VolumetricCloudInputsUsable(opened, inputs) || inputs.sceneColor.IsNull() ||
        cloudColor.IsNull() || cloudDepth.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened.compose.entry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    // 장면 색 = 장면 색 × 투과율 + 휘도(UE TStaticBlendState<CW_RGB, BO_Add, BF_One,
    // BF_SourceAlpha>)다.
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    SetBlend(pipeline.state, blend);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud compose pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    auto* parameters = graph.AllocateParameters<VolumetricCloudComposeParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.sceneDepth;
    parameters->cloudColor.texture = cloudColor;
    parameters->cloudColor.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudDepth.texture = cloudDepth;
    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(cloudColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(cloudDepth, graphics::ResourceAccess::SrvGraphics);
    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = opened.compose.slotMap;
    record.resourceMap = opened.compose.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(inputs.viewRectMin, inputs.renderSize);
    record.scissor = VolumetricCloudScissor(inputs.viewRectMin, inputs.renderSize);
    record.pipeline = handle.Value();
    record.what = "compose";
    record.failures = failures.Value();
    auto added = graph.AddPass(
        VolumetricCloudComposePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
