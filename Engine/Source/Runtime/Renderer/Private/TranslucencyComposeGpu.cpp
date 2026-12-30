#include <Renderer/TranslucencyComposeGpu.h>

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

// 분리 반투명 합성 pass다(Docs/Design/Renderer 28.4.2절 RS5c3).
namespace rocks::render {

namespace {

TraceScopeName TranslucencyComposePassName("Renderer.TranslucencyCompose");
TraceScopeName TranslucencyWhitePassName("Renderer.TranslucencyWhite");
TraceScopeName TranslucencyEmptyPassName("Renderer.TranslucencyEmpty");

// pass 람다가 값으로 잡는 기록이다.
struct TranslucencyComposeRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    // 표본 수에 맞는 파라미터 구조체(TranslucencyComposeParameters·
    // TranslucencyComposeMsaaParameters)다.
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

// clear만 하는 1×1 RGBA16Float 텍스처다.
Result<GraphTexture> CreateClearedTexel(RenderGraph& graph, uint32 sampleCount,
                                        const graphics::ClearColor& clear, TraceScopeName& pass,
                                        const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = RendererSceneColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.sampleCount = sampleCount;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    GraphColorTarget color;
    color.texture = texture.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = clear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color);
    auto added = graph.AddPass(pass, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                               [](GraphPassContext&) noexcept {});
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return texture;
}

} // namespace

Result<void> OpenTranslucencyCompose(Allocator& allocator, ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots,
                                     TranslucencyComposeShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer translucency composition needs FullscreenTriangleVertex in the "
                   "engine shader set (recook the engine shaders): {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    TranslucencyComposeShaders opened;
    opened.vertexEntry = vertex.Value();
    const FullscreenPixelType single{
        TranslucencyComposePixelType,
        shader::ShaderParameterLayoutOf<TranslucencyComposeParameters>()};
    const FullscreenPixelType msaa{
        TranslucencyComposeMsaaPixelType,
        shader::ShaderParameterLayoutOf<TranslucencyComposeMsaaParameters>()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, opened.vertexEntry, single,
                                              msaa, "translucency composition", opened.pixel);
        !pixels) {
        return pixels;
    }

    // alpha 통과 판(46.8절 HO5)은 같은 파라미터 구조체다.
    const FullscreenPixelType passthroughSingle{TranslucencyComposePassthroughPixelType,
                                                single.layout};
    const FullscreenPixelType passthroughMsaa{TranslucencyComposePassthroughMsaaPixelType,
                                              msaa.layout};
    if (auto pixels = OpenSampledFullscreenPixelShaders(
            allocator, shaders, slots, opened.vertexEntry, passthroughSingle, passthroughMsaa,
            "translucency composition (alpha passthrough)", opened.passthrough);
        !pixels) {
        return pixels;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddTranslucencyComposePass(RenderGraph& graph, PipelineCache& cache,
                                                ShaderSet& shaders,
                                                const TranslucencyComposeShaders& opened,
                                                const TranslucencyComposeInputs& inputs) noexcept {
    if (!opened.pixel.single.IsOpen() || !opened.passthrough.single.IsOpen() ||
        inputs.sceneColor.IsNull() || inputs.translucentTransmittance.IsNull()) {
        Log::Error(LogRenderer,
                   "Renderer translucency composition got unopened shaders or a null input "
                   "(scene color {Scene}, transmittance {Transmittance}); the "
                   "separated translucency is lost",
                   !inputs.sceneColor.IsNull(), !inputs.translucentTransmittance.IsNull());
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader* pixel =
        (inputs.passthroughAlpha ? opened.passthrough : opened.pixel).For(inputs.sampleCount);
    // 렌더러는 표본 수 판정에서 sampleRateShading과 열린 표본별 판을 요구하므로(31.9절 RS8b2) 이
    // Error는 호출 계약 위반에서만 난다.
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer translucency composition has no shader for {Samples} samples (sample "
                   "rate shading is missing or the count is not 1, 2 or 4); the separated "
                   "translucency is lost",
                   inputs.sampleCount);
        return Result<GraphTexture>::Failure(ErrorCode::Unsupported);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel->entry, RendererSceneColorFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.sampleCount = inputs.sampleCount;
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer translucency composition pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    // 분리 색이 없으면 아무것도 가리지 않는 색이다. 셰이더가 좌표를 텍스처 크기로 자른다.
    GraphTexture translucentColor = inputs.translucentColor;
    if (translucentColor.IsNull()) {
        auto empty = CreateClearedTexel(graph, inputs.sampleCount,
                                        graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f},
                                        TranslucencyEmptyPassName, "TranslucencyEmpty");
        if (!empty) {
            return empty;
        }

        translucentColor = empty.Value();
    }

    // UE ComposeToNewSceneColor처럼 새 장면 색에 쓴다(입력은 읽기만 한다).
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.bufferSize.x);
    desc.height = static_cast<uint32>(inputs.bufferSize.y);
    desc.format = RendererSceneColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.sampleCount = inputs.sampleCount;
    auto composed = graph.CreateTexture(desc, inputs.name);
    if (!composed) {
        return composed;
    }

    const void* parameters = nullptr;
    if (inputs.sampleCount == 1) {
        auto* single = graph.AllocateParameters<TranslucencyComposeParameters>();
        if (single != nullptr) {
            single->sceneColorInput.texture = inputs.sceneColor;
            single->translucentColor.texture = translucentColor;
            single->translucentTransmittance.texture = inputs.translucentTransmittance;
        }

        parameters = single;
    } else {
        auto* msaa = graph.AllocateParameters<TranslucencyComposeMsaaParameters>();
        if (msaa != nullptr) {
            msaa->sceneColorInput.texture = inputs.sceneColor;
            msaa->translucentColor.texture = translucentColor;
            msaa->translucentTransmittance.texture = inputs.translucentTransmittance;
        }

        parameters = msaa;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    // 사각형 밖은 장면 색 clear 값이다(MSAA resolve·후처리는 사각형만 읽는다).
    GraphColorTarget color;
    color.texture = composed.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = RendererSceneColorClear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(translucentColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.translucentTransmittance, graphics::ResourceAccess::SrvGraphics);
    TranslucencyComposeRecord record{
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
        failures.Value()};
    auto added = graph.AddPass(
        TranslucencyComposePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(새 장면 색이 clear 값으로 남는다 — 그래프마다 Error
            // 한 번).
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer translucency composition could not bind its resources; "
                               "the view scene color is lost this frame");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return composed;
}

Result<GraphTexture> CreateTranslucencyWhiteTexture(RenderGraph& graph,
                                                    uint32 sampleCount) noexcept {
    return CreateClearedTexel(graph, sampleCount, graphics::ClearColor{1.0f, 1.0f, 1.0f, 1.0f},
                              TranslucencyWhitePassName, "TranslucencyWhite");
}

} // namespace rocks::render
