#include <Renderer/LayeredRoughRefractionGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 겉층의 거친 굴절을 흐리는 pass 둘이다(Docs/Design/LayeredSurface 11.2절).
namespace rocks::render {

namespace {

TraceScopeName LayeredRoughHorizontalPassName("Renderer.LayeredRoughRefractionHorizontal");
TraceScopeName LayeredRoughVerticalPassName("Renderer.LayeredRoughRefractionVertical");

// pass 람다가 값으로 잡는 기록이다.
struct LayeredRoughRefractionRecord {
    explicit LayeredRoughRefractionRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const LayeredRoughRefractionParameters* parameters = nullptr;
    LayeredRoughRefractionConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

// 한 축을 흐려 새 텍스처에 쓴다. 최상층 빛은 세로 pass가 더한다.
Result<GraphTexture> AddLayeredRoughAxisPass(RenderGraph& graph,
                                             const LayeredRoughRefractionInputs& inputs,
                                             GraphTexture source, bool vertical,
                                             LayeredRoughRefractionRecord record) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.extent.x);
    desc.height = static_cast<uint32>(inputs.extent.y);
    desc.format = RendererSceneColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target =
        graph.CreateTexture(desc, vertical ? "SceneColor" : "LayeredRoughRefractionHorizontal");
    if (!target) {
        return target;
    }

    LayeredRoughRefractionParameters* parameters =
        graph.AllocateParameters<LayeredRoughRefractionParameters>();
    if (parameters == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneColorInput.texture = source;
    parameters->layeredTopLight.texture = inputs.topLight;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->layeredSurface.texture = inputs.layeredSurface;
    record.parameters = parameters;
    record.constants.blur = {vertical ? 0.0f : 1.0f, vertical ? 1.0f : 0.0f,
                             platform::PlatformMath::Sqrt(math::Max(inputs.blurScale, 0.0f)),
                             vertical ? 1.0f : 0.0f};

    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = RendererSceneColorClear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(source, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.topLight, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.layeredSurface, graphics::ResourceAccess::SrvGraphics);
    auto added = graph.AddPass(
        vertical ? LayeredRoughVerticalPassName : LayeredRoughHorizontalPassName,
        GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(그래프마다 Error 한 번).
            const bool bound =
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk() &&
                record.bindings.Apply(commands, record.slotMap) &&
                pass.SetParameters(*record.resourceMap, record.parameters);
            if (!bound) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer layered rough refraction could not bind its "
                                            "constants or resources; the view keeps the clear "
                                            "color");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return target;
}

} // namespace

Result<void> OpenLayeredRoughRefraction(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        LayeredRoughRefractionShaders& out) noexcept {
    auto pixel = shaders.FindEntry(LayeredRoughRefractionPixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer layered rough refraction needs FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    LayeredRoughRefractionShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto built = OpenFullscreenPixelShader(
            allocator, shaders, slots, opened.vertexEntry, pixel.Value(),
            shader::ShaderParameterLayoutOf<LayeredRoughRefractionParameters>(),
            graphics::PipelineBindingNames{}, "layered rough refraction", opened.pixel);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture>
AddLayeredRoughRefractionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                const LayeredRoughRefractionShaders& opened,
                                const LayeredRoughRefractionInputs& inputs) noexcept {
    if (!opened.pixel.IsOpen() || inputs.extent.x <= 0 || inputs.extent.y <= 0 ||
        inputs.bindings == nullptr || inputs.sceneColor.IsNull() || inputs.topLight.IsNull() ||
        inputs.depth.IsNull() || inputs.layeredSurface.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, RendererSceneColorFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(LayeredRoughRefractionConstants);
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer layered rough refraction pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    LayeredRoughRefractionRecord record(*inputs.bindings);
    record.slotMap = opened.pixel.slotMap;
    record.resourceMap = opened.pixel.resourceMap.Get();
    record.constants.viewRect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                 inputs.viewRectMin.x + inputs.renderSize.x,
                                 inputs.viewRectMin.y + inputs.renderSize.y};
    record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                         static_cast<float>(inputs.viewRectMin.y),
                                         static_cast<float>(inputs.renderSize.x),
                                         static_cast<float>(inputs.renderSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    record.pipeline = handle.Value();
    record.failures = failures.Value();
    auto horizontal = AddLayeredRoughAxisPass(graph, inputs, inputs.sceneColor, false, record);
    if (!horizontal) {
        return horizontal;
    }

    return AddLayeredRoughAxisPass(graph, inputs, horizontal.Value(), true, record);
}

} // namespace rocks::render
