#include <Renderer/SceneColorCopyGpu.h>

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

// 반투명 pass scene 공급의 장면 색 복사다(Docs/Design/Renderer 28.7절 RS5f).
namespace rocks::render {

namespace {

TraceScopeName SceneColorCopyPassName("Renderer.SceneColorCopy");

// pass 람다가 값으로 잡는 기록이다.
struct SceneColorCopyRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    // 표본 수에 맞는 파라미터 구조체(SceneColorCopyParameters·SceneColorCopyMsaaParameters)다.
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenSceneColorCopy(Allocator& allocator, ShaderSet& shaders,
                                const SharedConstantSlotTable& slots,
                                SceneColorCopyShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer scene color copy needs FullscreenTriangleVertex in the engine shader "
                   "set (recook the engine shaders): {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    SceneColorCopyShaders opened;
    opened.vertexEntry = vertex.Value();
    const FullscreenPixelType single{SceneColorCopyPixelType,
                                     shader::ShaderParameterLayoutOf<SceneColorCopyParameters>()};
    const FullscreenPixelType msaa{SceneColorCopyMsaaPixelType,
                                   shader::ShaderParameterLayoutOf<SceneColorCopyMsaaParameters>()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, opened.vertexEntry, single,
                                              msaa, "scene color copy", opened.pixel);
        !pixels) {
        return pixels;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddSceneColorCopyPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const SceneColorCopyShaders& opened,
                                           const SceneColorCopyInputs& inputs) noexcept {
    if (!opened.pixel.single.IsOpen()) {
        Log::Error(LogRenderer, "Renderer scene color copy was requested before its shaders "
                                "were opened; translucent scene reads are not supplied");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader* pixel = opened.pixel.For(inputs.sampleCount);
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer scene color copy has no shader for {Samples} samples (the shader "
                   "format does not cook the MSAA copy or the count is not 1, 2 or 4); translucent "
                   "scene reads are not supplied",
                   inputs.sampleCount);
        return Result<GraphTexture>::Failure(ErrorCode::Unsupported);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel->entry, SceneColorCopyFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer scene color copy pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    graphics::TextureDesc copyDesc;
    copyDesc.width = static_cast<uint32>(inputs.bufferSize.x);
    copyDesc.height = static_cast<uint32>(inputs.bufferSize.y);
    copyDesc.format = SceneColorCopyFormat;
    copyDesc.usage = graphics::TextureUsage::RenderTarget;
    auto copy = graph.CreateTexture(copyDesc, "SceneColorCopy");
    if (!copy) {
        return copy;
    }

    const void* parameters = nullptr;
    if (inputs.sampleCount == 1) {
        auto* single = graph.AllocateParameters<SceneColorCopyParameters>();
        if (single != nullptr) {
            single->sceneColorInput.texture = inputs.sceneColor;
        }

        parameters = single;
    } else {
        auto* msaa = graph.AllocateParameters<SceneColorCopyMsaaParameters>();
        if (msaa != nullptr) {
            msaa->sceneColorInput.texture = inputs.sceneColor;
        }

        parameters = msaa;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    // view 사각형만 쓴다(UE LoadAction NoAction — 사각형 밖은 정의하지 않는다).
    GraphColorTarget color;
    color.texture = copy.Value();
    color.load = GraphLoadAction::DontCare;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics);
    SceneColorCopyRecord record{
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
        SceneColorCopyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(투명 머티리얼의 SceneColor가 정의되지 않은 복사본을
            // 읽는다 — 그래프마다 Error 한 번).
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer scene color copy could not bind its resources; "
                               "translucent SceneColor reads are undefined this frame");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return copy;
}

graphics::SamplerDesc SceneColorCopySampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<GraphTexture> CreateSceneColorCopyBlackTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = SceneColorCopyFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SceneColorCopyBlack");
    if (!texture) {
        return texture;
    }

    const uint8 black[4] = {0, 0, 0, 0};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(black, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace rocks::render
