#include <Renderer/StationaryLightOverlapGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/StationaryLightOverlap.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 보기 모드 Stationary Light Overlap의 그래프 pass다(Docs/Design/Ignis 14.19.4절).
namespace rocks::render {

namespace {

TraceScopeName StationaryLightOverlapPassName("Renderer.StationaryLightOverlap");

// 셰이더가 읽는 버퍼의 이름 자리다(StationaryLightOverlapParameters의 버퍼 칸과 같은 이름).
graphics::PipelineBindingNames StationaryLightOverlapBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "overlapLights";
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct StationaryLightOverlapRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    // 목록이 없는 장면이면 nullptr다(지우기만 한다).
    const StationaryLightOverlapParameters* parameters = nullptr;
    StationaryLightOverlapConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
};

// 광원 버퍼다. 광원이 없어도 자원은 있어야 하므로 0 하나를 올린다.
Result<GraphBufferView> UploadOverlapLights(RenderGraph& graph,
                                            const StationaryLightOverlapInputs& inputs,
                                            uint32& channelled) noexcept {
    const usize vectors = inputs.lights.Size() * StationaryLightOverlapVectorsPerLight;
    auto packed = graph.Arena().TryNewArray<shader::ShaderFloat4>(vectors + 1);
    if (!packed) {
        return Result<GraphBufferView>::Failure(packed.Error());
    }

    const Span<shader::ShaderFloat4> rows(packed.Value().Data(), vectors + 1);
    rows[vectors] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    channelled =
        PackStationaryLightOverlap(inputs.lights, inputs.cameraLocation, rows.Left(vectors));
    return UploadFloat4Buffer(graph, rows, "StationaryLightOverlapLights");
}

void ExecuteStationaryLightOverlap(GraphPassContext& pass,
                                   const StationaryLightOverlapRecord& record) noexcept {
    if (record.parameters == nullptr) {
        return;
    }

    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    const bool bound =
        record.bindings.Apply(commands, record.slotMap).IsOk() &&
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk() &&
        pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
    if (!bound) {
        Log::Error(LogRenderer, "Renderer stationary light overlap could not bind its resources; "
                                "the view stays black");
        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

Result<void> OpenStationaryLightOverlap(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        StationaryLightOverlapShaders& out) noexcept {
    auto pixel = shaders.FindEntry(StationaryLightOverlapPixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer stationary light overlap needs FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        // NotFound는 "쿠킹하지 않음"으로 읽히므로 다른 오류로 알린다.
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer stationary light overlap shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<StationaryLightOverlapParameters>(), stages,
        StationaryLightOverlapBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer stationary light overlap resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> AddStationaryLightOverlapPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders,
                                           const StationaryLightOverlapShaders& opened,
                                           const StationaryLightOverlapInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.bindings = StationaryLightOverlapBindingNames();
    pipeline.state.drawConstantBytes = sizeof(StationaryLightOverlapConstants);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer stationary light overlap pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.clear = RendererSceneColorClear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color);
    const Vec2 viewMin(static_cast<float>(inputs.viewRectMin.x),
                       static_cast<float>(inputs.viewRectMin.y));
    const Vec2 viewSize(static_cast<float>(inputs.renderSize.x),
                        static_cast<float>(inputs.renderSize.y));
    StationaryLightOverlapRecord record{
        *inputs.bindings,
        opened.slotMap,
        opened.resourceMap.Get(),
        nullptr,
        {},
        graphics::Viewport{viewMin.x, viewMin.y, viewSize.x, viewSize.y, 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)},
        handle.Value()};
    if (inputs.hasLights) {
        uint32 channelled = 0;
        auto lights = UploadOverlapLights(graph, inputs, channelled);
        if (!lights) {
            return Result<void>::Failure(lights.Error());
        }

        auto* parameters = graph.AllocateParameters<StationaryLightOverlapParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->sceneDepth.texture = inputs.depth;
        parameters->overlapLights.view = lights.Value();
        accesses.Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
            .BufferView(lights.Value(), graphics::ResourceAccess::SrvGraphics);
        record.parameters = parameters;
        record.constants.counts =
            shader::ShaderUint4{static_cast<uint32>(inputs.lights.Size()), channelled, 0u, 0u};
    }

    auto added = graph.AddPass(
        StationaryLightOverlapPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteStationaryLightOverlap(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
