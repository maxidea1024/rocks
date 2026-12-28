#include <Renderer/StaticAmbientOcclusionGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 구운 조명에 화면 AO를 곱하는 pass다(Docs/Design/Renderer 30.6.8절 RS7e3).
namespace rocks::render {

namespace {

TraceScopeName StaticAmbientOcclusionPassName("Renderer.StaticAmbientOcclusion");

// pass 람다가 값으로 잡는 기록이다.
struct StaticAmbientOcclusionRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const StaticAmbientOcclusionParameters* parameters = nullptr;
    StaticAmbientOcclusionConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

// 네 채널 모두 결과 = 대상 × 셰이더 값이다.
graphics::ColorTargetBlend StaticAmbientOcclusionBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::Zero;
    blend.destinationColor = graphics::BlendFactor::SourceColor;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
    return blend;
}

} // namespace

bool StaticAmbientOcclusionNeeded(const RenderView& view, bool bakedLighting, bool screenOcclusion,
                                  const IndirectLightingResolution& resolution) noexcept {
    return bakedLighting && screenOcclusion && view.renderPath == RenderPath::Deferred &&
           view.lighting && view.post.ambientOcclusionStaticFraction > 0.0f &&
           !DynamicGiReplacesBakedDiffuse(resolution);
}

Result<void> OpenStaticAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        StaticAmbientOcclusionShaders& out) noexcept {
    auto pixel = shaders.FindEntry(StaticAmbientOcclusionPixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer static ambient occlusion needs FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    StaticAmbientOcclusionShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto created = OpenFullscreenPixelShader(
            allocator, shaders, slots, vertex.Value(), pixel.Value(),
            shader::ShaderParameterLayoutOf<StaticAmbientOcclusionParameters>(),
            graphics::PipelineBindingNames{}, "static ambient occlusion", opened.pixel);
        !created) {
        return created;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddStaticAmbientOcclusionPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders,
                                           const StaticAmbientOcclusionShaders& opened,
                                           const StaticAmbientOcclusionInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.sceneColor.IsNull() || inputs.gbufferB.IsNull() ||
        inputs.screenAmbientOcclusion.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(StaticAmbientOcclusionConstants);
    SetBlend(pipeline.state, StaticAmbientOcclusionBlend());
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer static ambient occlusion pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    auto* parameters = graph.AllocateParameters<StaticAmbientOcclusionParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->screenAmbientOcclusion.texture = inputs.screenAmbientOcclusion;
    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.screenAmbientOcclusion, graphics::ResourceAccess::SrvGraphics);
    StaticAmbientOcclusionRecord record;
    record.resourceMap = opened.pixel.resourceMap.Get();
    record.parameters = parameters;
    record.constants.fraction = shader::ShaderFloat4{inputs.fraction, 0.0f, 0.0f, 0.0f};
    record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                         static_cast<float>(inputs.viewRectMin.y),
                                         static_cast<float>(inputs.viewRectSize.x),
                                         static_cast<float>(inputs.viewRectSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.viewRectSize.x), static_cast<uint32>(inputs.viewRectSize.y)};
    record.pipeline = handle.Value();
    record.failures = failures.Value();
    auto added = graph.AddPass(
        StaticAmbientOcclusionPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer static ambient occlusion could not bind its resources; "
                               "baked lighting is drawn without ambient occlusion");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
