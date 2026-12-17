#include <Renderer/VolumetricCloudGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 볼륨 구름 엔진 pass 셋이다(Docs/Design/Renderer 44.5b절 VC2·44.5c절 VC3).
namespace rocks::render {

namespace {

// 그림자 맵 검정 1×1 texel byte 수(RGBA16Float 넷)다.
constexpr usize VolumetricCloudShadowBlackBytes = 8;

TraceScopeName VolumetricCloudDepthPassName("Renderer.VolumetricCloudDepth");
TraceScopeName VolumetricCloudComposePassName("Renderer.VolumetricCloudCompose");
TraceScopeName VolumetricCloudReconstructPassName("Renderer.VolumetricCloudReconstruct");
// 재구성 출력 개수(색·깊이)다.
constexpr uint32 VolumetricCloudReconstructTargetCount = 2;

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
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && inputs.halfSize.x > 0 &&
           inputs.halfSize.y > 0 && inputs.traceSize.x > 0 && inputs.traceSize.y > 0;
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

TraceScopeName VolumetricCloudShadowFilterPassName("Renderer.VolumetricCloudShadowFilter");
TraceScopeName VolumetricCloudShadowExpandPassName("Renderer.VolumetricCloudShadowExpand");
// 그림자 맵 CS 묶음 크기(8 × 8 — UE와 같다)다.
constexpr uint32 VolumetricCloudShadowGroupSize = 8;

graphics::PipelineBindingNames VolumetricCloudShadowBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "cloudShadowTarget";
    return names;
}

struct VolumetricCloudShadowRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const VolumetricCloudShadowFilterParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    uint32* failures = nullptr;
};

} // namespace

graphics::SamplerDesc VolumetricCloudSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

void FillCloudShadowMapResources(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                                 CloudShadowMapResources& out) noexcept {
    out.map0.texture = maps[0];
    out.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    out.map1.texture = maps[1];
    out.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
}

void AddCloudShadowMapAccesses(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                               graphics::ResourceAccess access,
                               GraphPassAccesses& accesses) noexcept {
    accesses.Texture(maps[0], access);
    if (maps[1] != maps[0]) {
        accesses.Texture(maps[1], access);
    }
}

Result<GraphTexture> CreateVolumetricCloudShadowBlackTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = VolumetricCloudShadowFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "VolumetricCloudShadowBlack");
    if (!texture) {
        return texture;
    }

    const uint8 black[VolumetricCloudShadowBlackBytes] = {};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0, Span<const uint8>(black, VolumetricCloudShadowBlackBytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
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

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudReconstructPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructParameters>(), "reconstruct",
            opened.reconstruct);
        !built) {
        return built;
    }

    // 그림자 맵 CS 둘(44.5d절 VC4)이다. 공유 상수를 쓰지 않는다.
    const shader::ShaderTypeName shadowTypes[VolumetricCloudShadowComputeCount] = {
        VolumetricCloudShadowFilterComputeType, VolumetricCloudShadowTemporalComputeType};
    for (uint32 index = 0; index < VolumetricCloudShadowComputeCount; ++index) {
        auto entry = shaders.FindEntry(shadowTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        const char* reason = nullptr;
        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>(),
            stages, VolumetricCloudShadowBindingNames(), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer volumetric cloud shadow {Type} resource map failed: {Reason}",
                       shadowTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        opened.shadowEntries[index] = entry.Value();
        opened.shadowMaps[index] = Move(map.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddVolumetricCloudShadowComputePass(RenderGraph& graph, PipelineCache& cache,
                                                         ShaderSet& shaders,
                                                         const VolumetricCloudShaders& opened,
                                                         VolumetricCloudShadowCompute kind,
                                                         GraphTexture source,
                                                         const IntVec2& outputSize) noexcept {
    using ResultType = Result<GraphTexture>;
    const uint32 index = static_cast<uint32>(kind);
    if (!opened.IsOpen() || source.IsNull() || outputSize.x <= 0 || outputSize.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.shadowEntries[index];
    request.state.bindings = VolumetricCloudShadowBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud shadow pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return ResultType::Failure(pipeline.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(outputSize.x);
    desc.height = static_cast<uint32>(outputSize.y);
    desc.format = VolumetricCloudShadowFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto output = graph.CreateTexture(desc, kind == VolumetricCloudShadowCompute::Filter
                                                ? "VolumetricCloudShadowFiltered"
                                                : "VolumetricCloudShadowExpanded");
    if (!output) {
        return ResultType::Failure(output.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(output.Value(), viewDesc);
    auto* parameters = graph.AllocateParameters<VolumetricCloudShadowFilterParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!write || parameters == nullptr || !failures) {
        return ResultType::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->cloudShadowSource.texture = source;
    parameters->cloudShadowTarget.view = write.Value();
    const ShaderResourceMap* resourceMap = opened.shadowMaps[index].Get();
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>(), parameters,
            resourceMap);
        !collected) {
        return ResultType::Failure(collected.Error());
    }

    VolumetricCloudShadowRecord record;
    record.resourceMap = resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups =
        ComputeGroupCount{(static_cast<uint32>(outputSize.x) + VolumetricCloudShadowGroupSize - 1) /
                              VolumetricCloudShadowGroupSize,
                          (static_cast<uint32>(outputSize.y) + VolumetricCloudShadowGroupSize - 1) /
                              VolumetricCloudShadowGroupSize,
                          1};
    record.failures = failures.Value();
    TraceScopeName& name = kind == VolumetricCloudShadowCompute::Filter
                               ? VolumetricCloudShadowFilterPassName
                               : VolumetricCloudShadowExpandPassName;
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(record.pipeline);
            if (!context.SetParameters(*record.resourceMap, record.parameters)) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 지우지 않은 값이다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer volumetric cloud shadow map pass could not bind its "
                               "resources; the shadow map is undefined this frame");
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(output.Value());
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
    desc.width = static_cast<uint32>(inputs.halfSize.x);
    desc.height = static_cast<uint32>(inputs.halfSize.y);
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
    record.viewport = VolumetricCloudViewport(IntVec2(), inputs.halfSize);
    record.scissor = VolumetricCloudScissor(IntVec2(), inputs.halfSize);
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

Result<VolumetricCloudTraceTargets>
AddVolumetricCloudReconstructPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened,
                                  const VolumetricCloudPassInputs& inputs,
                                  const VolumetricCloudReconstructSources& sources) noexcept {
    using ResultType = Result<VolumetricCloudTraceTargets>;
    if (!VolumetricCloudInputsUsable(opened, inputs) || sources.traceColor.IsNull() ||
        sources.traceDepth.IsNull() || sources.halfDepth.IsNull() ||
        sources.historyColor.IsNull() != sources.historyDepth.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened.reconstruct.entry, VolumetricCloudColorFormat);
    if (!request) {
        return ResultType::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.colorTargetCount = VolumetricCloudReconstructTargetCount;
    pipeline.state.colorFormats[1] = VolumetricCloudDepthFormat;
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud reconstruct pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return ResultType::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.halfSize.x);
    desc.height = static_cast<uint32>(inputs.halfSize.y);
    desc.format = VolumetricCloudColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto color = graph.CreateTexture(desc, "VolumetricCloudReconstructColor");
    desc.format = VolumetricCloudDepthFormat;
    auto depth = graph.CreateTexture(desc, "VolumetricCloudReconstructDepth");
    auto* parameters = graph.AllocateParameters<VolumetricCloudReconstructParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!color || !depth || parameters == nullptr || !failures) {
        return ResultType::Failure(!color   ? color.Error()
                                   : !depth ? depth.Error()
                                            : ErrorCode::OutOfMemory);
    }

    // history가 없으면 이번 추적 결과를 그 자리에 묶는다(상수 history 칸 0 — 셰이더가 읽지 않는다).
    const bool history = !sources.historyColor.IsNull();
    const SamplerOverride sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->traceColor.texture = sources.traceColor;
    parameters->traceColor.sampler = sampler;
    parameters->traceDepth.texture = sources.traceDepth;
    parameters->traceDepth.sampler = sampler;
    parameters->historyColor.texture = history ? sources.historyColor : sources.traceColor;
    parameters->historyColor.sampler = sampler;
    parameters->historyDepth.texture = history ? sources.historyDepth : sources.traceDepth;
    parameters->historyDepth.sampler = sampler;
    parameters->halfDepth.texture = sources.halfDepth;
    GraphPassAccesses accesses(graph);
    const GraphTexture outputs[VolumetricCloudReconstructTargetCount] = {color.Value(),
                                                                         depth.Value()};
    for (const GraphTexture output : outputs) {
        GraphColorTarget target;
        target.texture = output;
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
    }

    accesses.Texture(sources.traceColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(sources.traceDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(sources.halfDepth, graphics::ResourceAccess::SrvGraphics);
    if (history) {
        accesses.Texture(sources.historyColor, graphics::ResourceAccess::SrvGraphics)
            .Texture(sources.historyDepth, graphics::ResourceAccess::SrvGraphics);
    }

    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = opened.reconstruct.slotMap;
    record.resourceMap = opened.reconstruct.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(IntVec2(), inputs.halfSize);
    record.scissor = VolumetricCloudScissor(IntVec2(), inputs.halfSize);
    record.pipeline = handle.Value();
    record.what = "reconstruct";
    record.failures = failures.Value();
    auto added = graph.AddPass(
        VolumetricCloudReconstructPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    VolumetricCloudTraceTargets targets;
    targets.color = color.Value();
    targets.depth = depth.Value();
    return ResultType::Success(targets);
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
