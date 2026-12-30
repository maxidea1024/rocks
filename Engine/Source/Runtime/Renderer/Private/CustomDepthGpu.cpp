#include <Renderer/CustomDepthGpu.h>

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

// custom stencil 읽기 자원이다(Docs/Design/Renderer 51.9.5절 PP6b).
namespace rocks::render {

namespace {

TraceScopeName CustomStencilCopyPassName("Renderer.CustomStencilCopy");

// 사본 형식이다. 다른 장치의 스텐실 view처럼 G 채널로 읽도록 두 채널이다.
constexpr graphics::PixelFormat CustomStencilCopyFormat = graphics::PixelFormat::RG8Uint;

// pass 람다가 값으로 잡는 기록이다.
struct CustomStencilCopyRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenCustomStencilCopy(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   CustomStencilCopyShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(CustomStencilCopyPixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    CustomStencilCopyShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto mapped = OpenFullscreenPixelShader(
            allocator, shaders, slots, opened.vertexEntry, pixel.Value(),
            shader::ShaderParameterLayoutOf<CustomStencilCopyParameters>(), {},
            "custom stencil copy", opened.pixel);
        !mapped) {
        return mapped;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTextureView> CreateCustomStencilView(RenderGraph& graph,
                                                 GraphTexture customDepth) noexcept {
    graphics::TextureViewDesc desc;
    desc.plane = 1;
    return graph.CreateTextureView(customDepth, desc);
}

Result<GraphTextureView> AddCustomStencilCopyPass(RenderGraph& graph, PipelineCache& cache,
                                                  ShaderSet& shaders,
                                                  const CustomStencilCopyShaders& opened,
                                                  GraphTextureView stencil,
                                                  IntVec2 bufferSize) noexcept {
    if (!opened.pixel.IsOpen()) {
        return Result<GraphTextureView>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, CustomStencilCopyFormat);
    if (!request) {
        return Result<GraphTextureView>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer custom stencil copy pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTextureView>::Failure(handle.Error());
    }

    graphics::TextureDesc copyDesc;
    copyDesc.width = static_cast<uint32>(bufferSize.x);
    copyDesc.height = static_cast<uint32>(bufferSize.y);
    copyDesc.format = CustomStencilCopyFormat;
    copyDesc.usage = graphics::TextureUsage::RenderTarget;
    auto copy = graph.CreateTexture(copyDesc, "CustomStencilCopy");
    if (!copy) {
        return Result<GraphTextureView>::Failure(copy.Error());
    }

    auto* parameters = graph.AllocateParameters<CustomStencilCopyParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<GraphTextureView>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->customStencilInput.view = stencil;
    GraphColorTarget color;
    color.texture = copy.Value();
    color.load = GraphLoadAction::DontCare;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).TextureView(stencil, graphics::ResourceAccess::SrvGraphics);
    const CustomStencilCopyRecord record{
        opened.pixel.resourceMap.Get(),
        parameters,
        graphics::Viewport{0.0f, 0.0f, static_cast<float>(copyDesc.width),
                           static_cast<float>(copyDesc.height), 0.0f, 1.0f},
        graphics::ScissorRect{0u, 0u, copyDesc.width, copyDesc.height},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        CustomStencilCopyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer custom stencil copy could not bind its resources; "
                               "CustomStencil reads are undefined this frame");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<GraphTextureView>::Failure(added.Error());
    }

    return graph.CreateTextureView(copy.Value(), graphics::TextureViewDesc{});
}

Result<GraphTextureView> CreateEmptyCustomStencil(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = CustomStencilCopyFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "CustomStencilEmpty");
    if (!texture) {
        return Result<GraphTextureView>::Failure(texture.Error());
    }

    const uint8 zero[2] = {0, 0};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zero, 2));
        !uploaded) {
        return Result<GraphTextureView>::Failure(uploaded.Error());
    }

    return graph.CreateTextureView(texture.Value(), graphics::TextureViewDesc{});
}

} // namespace rocks::render
