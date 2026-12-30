#include <Renderer/SingleLayerWaterGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/RectLightLtc.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 물 반사 합성 pass다(Docs/Design/Renderer 32.13절 RS9d3c).
namespace rocks::render {

namespace {

TraceScopeName SingleLayerWaterCompositePassName("Renderer.SingleLayerWaterComposite");
// 광원 자원의 버퍼 view 이름 자리다(조명 pass와 같은 HLSL 이름).
constexpr uint32 WaterCompositeLightDataSlot = 0;
constexpr uint32 WaterCompositeLightGridSlot = 1;
constexpr uint32 WaterCompositeVirtualShadowPagesSlot = 2;

graphics::PipelineBindingNames WaterCompositeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[WaterCompositeLightDataSlot] = "forwardLight_lightData";
    names.bufferViews[WaterCompositeLightGridSlot] = "forwardLight_lightGrid";
    names.bufferViews[WaterCompositeVirtualShadowPagesSlot] = "forwardLight_virtualShadowPages";
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct WaterCompositeRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SingleLayerWaterCompositeParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenSingleLayerWaterComposite(Allocator& allocator, ShaderSet& shaders,
                                           const SharedConstantSlotTable& slots,
                                           SingleLayerWaterCompositeShaders& out) noexcept {
    auto pixel =
        shaders.FindEntry(SingleLayerWaterCompositePixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer water composite needs FullscreenTriangleVertex in the engine shader "
                   "set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer water composite shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<SingleLayerWaterCompositeParameters>(), stages,
        WaterCompositeBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer water composite resource map failed: {Reason}",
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

Result<void> AddSingleLayerWaterCompositePass(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders,
                                              const SingleLayerWaterCompositeShaders& opened,
                                              const DeferredLightingInputs& lighting,
                                              GraphTexture depthWithoutWater) noexcept {
    if (opened.resourceMap == nullptr || lighting.bindings == nullptr ||
        depthWithoutWater.IsNull() || lighting.screenSpaceReflections.IsNull() ||
        lighting.virtualShadows.pages.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    // UE TStaticBlendState<CW_RGB, BO_Add, BF_One,
    // BF_SourceAlpha>(SingleLayerWaterRendering.cpp:1814).
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    pipeline.state.blend[0] = blend;
    pipeline.state.bindings = WaterCompositeBindingNames();
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer water composite pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    SingleLayerWaterCompositeParameters* parameters =
        graph.AllocateParameters<SingleLayerWaterCompositeParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = lighting.depth;
    parameters->sceneDepthWithoutWater.texture = depthWithoutWater;
    parameters->gbufferA.texture = lighting.gbufferA;
    parameters->gbufferB.texture = lighting.gbufferB;
    parameters->gbufferC.texture = lighting.gbufferC;
    parameters->screenSpaceReflections.texture = lighting.screenSpaceReflections;
    parameters->forwardLight.lightData.view = lighting.lightData;
    parameters->forwardLight.lightGrid.view = lighting.lightGrid;
    parameters->forwardLight.shadowAtlas.texture = lighting.shadowAtlas;
    parameters->forwardLight.virtualShadowPages.view = lighting.virtualShadows.pages;
    parameters->forwardLight.virtualShadowPool.texture = lighting.virtualShadows.pool;
    parameters->forwardLight.skyLightCube.texture = lighting.skyLightCube;
    parameters->forwardLight.skyLightCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->forwardLight.skyIrradiance.texture = lighting.skyIrradiance;
    parameters->forwardLight.reflectionCubeArray.texture = lighting.reflectionCubeArray;
    parameters->forwardLight.reflectionCubeArray.sampler =
        SamplerOverride::Of(SkyLightCubeSampler());
    parameters->forwardLight.preintegratedGf.texture = lighting.preintegratedGf;
    parameters->forwardLight.indirectOcclusion.texture = lighting.screenAmbientOcclusion;
    parameters->forwardLight.indirectIrradiance.texture = lighting.screenIndirectIrradiance;
    parameters->forwardLight.subsurfaceProfileAtlas.texture = lighting.subsurfaceProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.texture = lighting.lightProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters->forwardLight.rectLightAtlas.texture = lighting.rectLightAtlas;
    parameters->forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());

    GraphColorTarget color;
    color.texture = lighting.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(lighting.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(depthWithoutWater, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferA, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferC, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.screenSpaceReflections, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.screenAmbientOcclusion, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.screenIndirectIrradiance, graphics::ResourceAccess::SrvGraphics)
        .BufferView(lighting.lightData, graphics::ResourceAccess::SrvGraphics)
        .BufferView(lighting.lightGrid, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.shadowAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.skyLightCube, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.skyIrradiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.reflectionCubeArray, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.preintegratedGf, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.lightProfileAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.rectLightAtlas, graphics::ResourceAccess::SrvGraphics);
    DeclareVirtualShadowReads(lighting.virtualShadows, graphics::ResourceAccess::SrvGraphics,
                              accesses);

    WaterCompositeRecord record{*lighting.bindings,
                                opened.slotMap,
                                opened.resourceMap.Get(),
                                parameters,
                                graphics::Viewport{static_cast<float>(lighting.viewRectMin.x),
                                                   static_cast<float>(lighting.viewRectMin.y),
                                                   static_cast<float>(lighting.renderSize.x),
                                                   static_cast<float>(lighting.renderSize.y), 0.0f,
                                                   1.0f},
                                graphics::ScissorRect{static_cast<uint32>(lighting.viewRectMin.x),
                                                      static_cast<uint32>(lighting.viewRectMin.y),
                                                      static_cast<uint32>(lighting.renderSize.x),
                                                      static_cast<uint32>(lighting.renderSize.y)},
                                handle.Value(),
                                failures.Value()};
    auto added = graph.AddPass(
        SingleLayerWaterCompositePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer water composite could not bind its constants "
                                            "or resources; the pass adds no reflection");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
