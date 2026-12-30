#include <Renderer/TranslucentHoldoutGpu.h>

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

// 반투명 holdout 누적의 초기화·합성 pass다(Docs/Design/Renderer 46.7절 HO4).
namespace rocks::render {

namespace {

TraceScopeName TranslucentHoldoutInitPassName("Renderer.TranslucentHoldoutInit");
TraceScopeName TranslucentHoldoutComposePassName("Renderer.TranslucentHoldoutCompose");

// pass 람다가 값으로 잡는 기록이다.
struct TranslucentHoldoutRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    // 표본 수에 맞는 파라미터 구조체(TranslucentHoldoutInputParameters·*MsaaParameters)다.
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
    const char* what = nullptr;
};

// 초기화와 합성의 공통 몸체다. compose면 장면 색 alpha만 쓰고 대상을 읽어 들인다(Load), 아니면
// 대상을 지운다.
Result<void> AddTranslucentHoldoutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const TranslucentHoldoutShaders& opened,
                                       const TranslucentHoldoutPassInputs& inputs,
                                       bool compose) noexcept {
    const char* what = compose ? "translucent holdout composition" : "translucent holdout init";
    if (!opened.IsOpen()) {
        Log::Error(LogRenderer,
                   "Renderer {What} was requested before its shaders were opened; the view "
                   "alpha holdout of translucent surfaces is not applied",
                   what);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SampledFullscreenPixelShaders& sampled = compose ? opened.compose : opened.init;
    const FullscreenPixelShader* pixel = sampled.For(inputs.sampleCount);
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer {What} has no shader for {Samples} samples (the shader format does "
                   "not cook the per-sample pass or the count is not 1, 2 or 4); the view alpha "
                   "holdout of translucent surfaces is not applied",
                   what, inputs.sampleCount);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel->entry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.sampleCount = inputs.sampleCount;
    if (compose) {
        pipeline.state.blend[0] = TranslucentHoldoutComposeBlend();
    }

    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer {What} pipeline could not be created: {Error}", what,
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    const void* parameters = nullptr;
    if (inputs.sampleCount == 1) {
        auto* single = graph.AllocateParameters<TranslucentHoldoutInputParameters>();
        if (single != nullptr) {
            single->holdoutInput.texture = inputs.source;
        }

        parameters = single;
    } else {
        auto* msaa = graph.AllocateParameters<TranslucentHoldoutInputMsaaParameters>();
        if (msaa != nullptr) {
            msaa->holdoutInput.texture = inputs.source;
        }

        parameters = msaa;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = inputs.target;
    if (compose) {
        color.load = GraphLoadAction::Load;
    } else {
        color.load = GraphLoadAction::Clear;
        color.clear = TranslucentHoldoutClear;
    }

    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(inputs.source, graphics::ResourceAccess::SrvGraphics);
    TranslucentHoldoutRecord record{
        pixel->resourceMap.Get(),
        parameters,
        graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                           static_cast<float>(inputs.viewRectMin.y),
                           static_cast<float>(inputs.renderSize.x),
                           static_cast<float>(inputs.renderSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)},
        handle.Value(),
        failures.Value(),
        what};
    auto added = graph.AddPass(
        compose ? TranslucentHoldoutComposePassName : TranslucentHoldoutInitPassName,
        GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(장면 색 alpha가 반투명 holdout 없이 남는다 — 그래프마다
            // Error 한 번).
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer {What} could not bind its resources; the view alpha "
                               "holdout of translucent surfaces is wrong this frame",
                               record.what);
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> OpenTranslucentHoldout(Allocator& allocator, ShaderSet& shaders,
                                    const SharedConstantSlotTable& slots,
                                    TranslucentHoldoutShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer translucent holdout needs FullscreenTriangleVertex in the engine "
                   "shader set (recook the engine shaders): {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    TranslucentHoldoutShaders opened;
    opened.vertexEntry = vertex.Value();
    const shader::ShaderParameterLayout& single =
        shader::ShaderParameterLayoutOf<TranslucentHoldoutInputParameters>();
    const shader::ShaderParameterLayout& msaa =
        shader::ShaderParameterLayoutOf<TranslucentHoldoutInputMsaaParameters>();
    if (auto pixels = OpenSampledFullscreenPixelShaders(
            allocator, shaders, slots, opened.vertexEntry,
            {TranslucentHoldoutInitPixelType, single}, {TranslucentHoldoutInitMsaaPixelType, msaa},
            "translucent holdout init", opened.init);
        !pixels) {
        return pixels;
    }

    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, opened.vertexEntry,
                                              {TranslucentHoldoutComposePixelType, single},
                                              {TranslucentHoldoutComposeMsaaPixelType, msaa},
                                              "translucent holdout composition", opened.compose);
        !pixels) {
        return pixels;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddTranslucentHoldoutInitPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders,
                                           const TranslucentHoldoutShaders& opened,
                                           const TranslucentHoldoutPassInputs& inputs) noexcept {
    return AddTranslucentHoldoutPass(graph, cache, shaders, opened, inputs, false);
}

Result<void> AddTranslucentHoldoutComposePass(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders,
                                              const TranslucentHoldoutShaders& opened,
                                              const TranslucentHoldoutPassInputs& inputs) noexcept {
    return AddTranslucentHoldoutPass(graph, cache, shaders, opened, inputs, true);
}

graphics::ColorTargetBlend TranslucentHoldoutComposeBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = false;
    blend.writeMask = graphics::ColorWriteMask::Alpha;
    return blend;
}

} // namespace rocks::render
