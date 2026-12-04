#include <Renderer/HeightFogGpu.h>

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

// height fog pass다(Docs/Design/Renderer 28.2절 RS5a).
namespace rocks::render {

namespace {

TraceScopeName HeightFogPassName("Renderer.HeightFog");

// UE 안개 블렌드다(TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_SourceAlpha>).
constexpr graphics::ColorTargetBlend HeightFogBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    return blend;
}

// pass 람다가 값으로 잡는 기록이다.
struct HeightFogRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const HeightFogParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenHeightFog(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots, HeightFogShaders& out) noexcept {
    auto pixel = shaders.FindEntry(HeightFogPixelType.hash, shader::NoVertexInputType);
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!pixel || !vertex) {
        Log::Error(LogRenderer,
                   "Renderer height fog needs HeightFogPixel and FullscreenTriangleVertex in the "
                   "engine shader set (recook the engine shaders): {Error}",
                   ErrorCodeName(!pixel ? pixel.Error() : vertex.Error()));
        return Result<void>::Failure(!pixel ? pixel.Error() : vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer height fog shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap =
        ShaderResourceMap::Build(allocator, shader::ShaderParameterLayoutOf<HeightFogParameters>(),
                                 stages, graphics::PipelineBindingNames{}, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer height fog resource map failed: {Reason}",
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

Result<void> AddHeightFogPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const HeightFogShaders& opened,
                              const HeightFogInputs& inputs) noexcept {
    if (opened.resourceMap == nullptr || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    SetBlend(pipeline.state, HeightFogBlend());
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer height fog pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    HeightFogParameters* parameters = graph.AllocateParameters<HeightFogParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.depth;
    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics);

    HeightFogRecord record{*inputs.bindings,
                           opened.slotMap,
                           opened.resourceMap.Get(),
                           parameters,
                           graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                              static_cast<float>(inputs.viewRectMin.y),
                                              static_cast<float>(inputs.renderSize.x),
                                              static_cast<float>(inputs.renderSize.y), 0.0f, 1.0f},
                           graphics::ScissorRect{static_cast<uint32>(inputs.viewRectMin.x),
                                                 static_cast<uint32>(inputs.viewRectMin.y),
                                                 static_cast<uint32>(inputs.renderSize.x),
                                                 static_cast<uint32>(inputs.renderSize.y)},
                           handle.Value(),
                           failures.Value()};
    auto added = graph.AddPass(
        HeightFogPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(틀린 값을 조용히 쓰지 않는다 — 그래프마다 Error 한 번).
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer height fog could not bind its constants or "
                                            "resources; the pass adds no fog");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
