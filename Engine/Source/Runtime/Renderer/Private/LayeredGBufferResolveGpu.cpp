#include <Renderer/LayeredGBufferResolveGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 다층 표면 화소 데이터 해독 pass다(Docs/Design/LayeredSurface 8.7절).
namespace rocks::render {

namespace {

TraceScopeName LayeredGBufferResolvePassName("Renderer.LayeredGBufferResolve");

// pass 람다가 값으로 잡는 기록이다.
struct LayeredGBufferResolveRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const LayeredGBufferResolveParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenLayeredGBufferResolve(Allocator& allocator, ShaderSet& shaders,
                                       bool clearCoatBottomNormal, bool irisNormal,
                                       LayeredGBufferResolveShaders& out) noexcept {
    if (auto present =
            shaders.FindEntry(LayeredGBufferResolvePixelType.hash, shader::NoVertexInputType);
        !present) {
        return Result<void>::Failure(present.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer layered surface resolve needs FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    LayeredGBufferResolveShaders opened;
    opened.vertexEntry = vertex.Value();
    constexpr uint32 VariantPermutations[LayeredGBufferResolveVariants] = {
        0, LayeredGBufferResolveCustomData, LayeredGBufferResolveStaticShadow};
    for (uint32 variant = 0; variant < LayeredGBufferResolveVariants; ++variant) {
        const uint32 permutation =
            (clearCoatBottomNormal ? DeferredLightingClearCoatBottomNormal : 0u) |
            (irisNormal ? DeferredLightingIrisNormal : 0u) | VariantPermutations[variant];
        auto pixel = shaders.FindEntry(LayeredGBufferResolvePixelType.hash,
                                       shader::NoVertexInputType, permutation);
        if (!pixel) {
            Log::Error(LogRenderer,
                       "Renderer layered surface resolve needs the permutation {Permutation} in "
                       "the engine shader set (recook the engine shaders): {Error}",
                       permutation, ErrorCodeName(pixel.Error()));
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                       shaders.BindingLayout(pixel.Value())};
        const char* reason = nullptr;
        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<LayeredGBufferResolveParameters>(), stages,
            graphics::PipelineBindingNames{}, &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer layered surface resolve resource map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        opened.pixelEntries[variant] = pixel.Value();
        opened.resourceMaps[variant] = Move(map.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddLayeredGBufferResolvePass(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders,
                                          const LayeredGBufferResolveShaders& opened,
                                          const LayeredGBufferResolveInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.surface.IsNull() || inputs.topLayer.IsNull() ||
        inputs.gbufferA.IsNull() || inputs.gbufferB.IsNull() || inputs.gbufferC.IsNull() ||
        (inputs.staticShadow && inputs.gbufferD.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 variant = inputs.gbufferD.IsNull() ? 0u : (inputs.staticShadow ? 2u : 1u);
    auto request =
        FullscreenPipelineRequest(shaders, opened.pixelEntries[variant], RendererGBufferAFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    constexpr uint32 BaseTargets = 3;
    pipeline.state.colorTargetCount = BaseTargets + variant;
    pipeline.state.colorFormats[1] = RendererGBufferBFormat;
    pipeline.state.colorFormats[2] = RendererGBufferCFormat;
    for (uint32 target = BaseTargets; target < pipeline.state.colorTargetCount; ++target) {
        pipeline.state.colorFormats[target] = RendererGBufferDFormat;
    }

    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer layered surface resolve pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    auto* parameters = graph.AllocateParameters<LayeredGBufferResolveParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->layeredSurface.texture = inputs.surface;
    parameters->layeredTopLayer.texture = inputs.topLayer;
    GraphPassAccesses accesses(graph);
    const GraphTexture targets[] = {inputs.gbufferA, inputs.gbufferB, inputs.gbufferC,
                                    inputs.gbufferD, inputs.gbufferD};
    for (uint32 index = 0; index < BaseTargets + variant; ++index) {
        GraphColorTarget target;
        target.texture = targets[index];
        target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
        if (index == BaseTargets + GBufferStaticShadowLayer) {
            target.slice = GBufferStaticShadowLayer;
            target.clear = graphics::ClearColor{1.0f, 1.0f, 1.0f, 1.0f};
        }

        accesses.ColorTarget(target);
    }

    accesses.Texture(inputs.surface, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.topLayer, graphics::ResourceAccess::SrvGraphics);
    const LayeredGBufferResolveRecord record{
        opened.resourceMaps[variant].Get(),
        parameters,
        graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                           static_cast<float>(inputs.viewRectMin.y),
                           static_cast<float>(inputs.viewRectSize.x),
                           static_cast<float>(inputs.viewRectSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.viewRectSize.x), static_cast<uint32>(inputs.viewRectSize.y)},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        LayeredGBufferResolvePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer layered surface resolve could not bind its "
                                            "resources; the view has no surface data");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
