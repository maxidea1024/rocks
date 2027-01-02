#include <Renderer/ScreenSpaceReflectionsGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// screen-space 반사 pass다(Docs/Design/Renderer 34.2절 RS10b).
namespace rocks::render {

namespace {

TraceScopeName ScreenSpaceReflectionsPassName("Renderer.ScreenSpaceReflections");
TraceScopeName WaterScreenSpaceReflectionsPassName("Renderer.WaterScreenSpaceReflections");

struct ScreenSpaceReflectionRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const ScreenSpaceReflectionParameters* parameters = nullptr;
    ScreenSpaceReflectionConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

TraceScopeName ScreenSpaceReflectionsTemporalPassName("Renderer.ScreenSpaceReflectionsTemporal");

struct ScreenSpaceReflectionTemporalRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const ScreenSpaceReflectionTemporalParameters* parameters = nullptr;
    ScreenSpaceReflectionTemporalConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenScreenSpaceReflections(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        ScreenSpaceReflectionShaders& out) noexcept {
    // Deferred를 쿠킹하지 않은 집합은 PS가 없다(로그 없음).
    if (auto present =
            shaders.FindEntry(ScreenSpaceReflectionsPixelType.hash, shader::NoVertexInputType);
        !present) {
        return Result<void>::Failure(present.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer screen space reflections need FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    out.vertexEntry = vertex.Value();
    for (uint32 quality = 0; quality < ScreenSpaceReflectionShaders::QualityCount; ++quality) {
        auto pixel = shaders.FindEntry(ScreenSpaceReflectionsPixelType.hash,
                                       shader::NoVertexInputType, quality);
        if (!pixel) {
            Log::Error(LogRenderer,
                       "Renderer screen space reflections need the ScreenSpaceReflectionsPixel "
                       "permutation SSR_QUALITY={Quality} in the engine shader set: {Error}",
                       quality + 1, ErrorCodeName(pixel.Error()));
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                       shaders.BindingLayout(pixel.Value())};
        const char* reason = nullptr;
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        auto resourceMap =
            slotMap
                ? ShaderResourceMap::Build(
                      allocator, shader::ShaderParameterLayoutOf<ScreenSpaceReflectionParameters>(),
                      stages, graphics::PipelineBindingNames{}, &reason)
                : Result<ShaderResourceMap>::Failure(slotMap.Error());
        if (!slotMap || !resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer screen space reflections binding map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(!slotMap ? slotMap.Error() : resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        out.pixelEntries[quality] = pixel.Value();
        out.slotMaps[quality] = slotMap.Value();
        out.resourceMaps[quality] = Move(owned.Value());
    }

    return Result<void>::Success();
}

Result<GraphTexture>
AddScreenSpaceReflectionsPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const ScreenSpaceReflectionShaders& opened,
                              const ScreenSpaceReflectionInputs& inputs) noexcept {
    const uint32 quality = static_cast<uint32>(inputs.setup.quality);
    if (quality == 0 || quality > ScreenSpaceReflectionShaders::QualityCount ||
        inputs.bindings == nullptr || opened.resourceMaps[quality - 1] == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 slot = quality - 1;
    auto request =
        FullscreenPipelineRequest(shaders, opened.pixelEntries[slot], ScreenSpaceReflectionFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(ScreenSpaceReflectionConstants);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer screen space reflections pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.bufferSize.x);
    desc.height = static_cast<uint32>(inputs.bufferSize.y);
    desc.format = ScreenSpaceReflectionFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, inputs.setup.waterOnly ? "WaterScreenSpaceReflections"
                                                                   : "ScreenSpaceReflections");
    ScreenSpaceReflectionParameters* parameters =
        graph.AllocateParameters<ScreenSpaceReflectionParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!target || parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferC.texture = inputs.gbufferC;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->hzb.texture = inputs.hzb;
    parameters->sceneVelocity.texture = inputs.velocity;
    parameters->sceneColor.texture = inputs.sceneColor;

    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferA, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferC, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.hzb, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.velocity, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics);

    const ScreenSpaceReflectionSetup& setup = inputs.setup;
    ScreenSpaceReflectionRecord record{
        *inputs.bindings,
        opened.slotMaps[slot],
        opened.resourceMaps[slot].Get(),
        parameters,
        ToShader(setup),
        graphics::Viewport{static_cast<float>(setup.rectMin.x), static_cast<float>(setup.rectMin.y),
                           static_cast<float>(setup.rectSize.x),
                           static_cast<float>(setup.rectSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(setup.rectMin.x), static_cast<uint32>(setup.rectMin.y),
            static_cast<uint32>(setup.rectSize.x), static_cast<uint32>(setup.rectSize.y)},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        setup.waterOnly ? WaterScreenSpaceReflectionsPassName : ScreenSpaceReflectionsPassName,
        GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 지운 0이다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer screen space reflections could not bind "
                               "their constants or resources; no reflection is traced");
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

Result<GraphTexture> CreateScreenSpaceReflectionsEmptyTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = ScreenSpaceReflectionFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "ScreenSpaceReflectionsEmpty");
    if (!texture) {
        return texture;
    }

    const uint8 zero[8] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zero, 8));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<void>
OpenScreenSpaceReflectionsTemporal(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   ScreenSpaceReflectionTemporalShaders& out) noexcept {
    // Deferred를 쿠킹하지 않은 집합은 PS가 없다(로그 없음).
    auto pixel =
        shaders.FindEntry(ScreenSpaceReflectionsTemporalPixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(
            LogRenderer,
            "Renderer screen space reflection temporal filter needs FullscreenTriangleVertex "
            "in the engine shader set: {Error}",
            ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    auto resourceMap =
        slotMap ? ShaderResourceMap::Build(
                      allocator,
                      shader::ShaderParameterLayoutOf<ScreenSpaceReflectionTemporalParameters>(),
                      stages, graphics::PipelineBindingNames{}, &reason)
                : Result<ShaderResourceMap>::Failure(slotMap.Error());
    if (!slotMap || !resourceMap) {
        Log::Error(LogRenderer,
                   "Renderer screen space reflection temporal filter binding map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(!slotMap ? slotMap.Error() : resourceMap.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(owned.Value());
    return Result<void>::Success();
}

Result<GraphTexture>
AddScreenSpaceReflectionsTemporalPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const ScreenSpaceReflectionTemporalShaders& opened,
                                      const ScreenSpaceReflectionTemporalInputs& inputs) noexcept {
    if (inputs.bindings == nullptr || opened.resourceMap == nullptr || inputs.depth.IsNull() ||
        inputs.velocity.IsNull() || inputs.reflections.IsNull() || inputs.history.IsNull() ||
        inputs.exposure.IsNull() || inputs.bufferSize.x <= 0 || inputs.bufferSize.y <= 0) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened.pixelEntry, ScreenSpaceReflectionFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(ScreenSpaceReflectionTemporalConstants);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer screen space reflection temporal filter pipeline could not be "
                   "created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.bufferSize.x);
    desc.height = static_cast<uint32>(inputs.bufferSize.y);
    desc.format = ScreenSpaceReflectionFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "ScreenSpaceReflectionsTemporal");
    ScreenSpaceReflectionTemporalParameters* parameters =
        graph.AllocateParameters<ScreenSpaceReflectionTemporalParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!target || parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.depth;
    parameters->sceneVelocity.texture = inputs.velocity;
    parameters->reflections.texture = inputs.reflections;
    parameters->historyTexture.texture = inputs.history;
    parameters->exposure.texture = inputs.exposure;

    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.velocity, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.reflections, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.history, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.exposure, graphics::ResourceAccess::SrvGraphics);

    const ScreenSpaceReflectionTemporalSetup& setup = inputs.setup;
    ScreenSpaceReflectionTemporalRecord record{
        *inputs.bindings,
        opened.slotMap,
        opened.resourceMap.Get(),
        parameters,
        ToShader(setup),
        graphics::Viewport{static_cast<float>(setup.rectMin.x), static_cast<float>(setup.rectMin.y),
                           static_cast<float>(setup.rectSize.x),
                           static_cast<float>(setup.rectSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(setup.rectMin.x), static_cast<uint32>(setup.rectMin.y),
            static_cast<uint32>(setup.rectSize.x), static_cast<uint32>(setup.rectSize.y)},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        ScreenSpaceReflectionsTemporalPassName, GraphPassKind::Raster, GraphPassFlags::None,
        accesses, [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 지운 0이다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer screen space reflection temporal filter could not bind "
                               "its constants or resources; reflections are cleared");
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

} // namespace rocks::render
