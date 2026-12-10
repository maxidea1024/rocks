#include <Renderer/SubsurfaceRecombineGpu.h>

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

// SubsurfaceProfile 재합성 pass다(Docs/Design/Renderer 32.6.13절 RS9b2b).
namespace rocks::render {

namespace {

TraceScopeName SubsurfaceRecombinePassName("Renderer.SubsurfaceRecombine");

// pass 람다가 값으로 잡는 기록이다.
struct SubsurfaceRecombineRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const SubsurfaceRecombineParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenSubsurfaceRecombine(Allocator& allocator, ShaderSet& shaders,
                                     SubsurfaceRecombineShaders& out) noexcept {
    // Deferred를 쿠킹하지 않은 집합에는 없다(NotFound — 로그 없음).
    auto pixel = shaders.FindEntry(SubsurfaceRecombinePixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer subsurface recombine needs FullscreenTriangleVertex in the engine "
                   "shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<SubsurfaceRecombineParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer subsurface recombine resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<GraphTexture> AddSubsurfaceRecombinePass(RenderGraph& graph, PipelineCache& cache,
                                                ShaderSet& shaders,
                                                const SubsurfaceRecombineShaders& opened,
                                                const SubsurfaceRecombineInputs& inputs) noexcept {
    if (opened.resourceMap == nullptr || inputs.extent.x <= 0 || inputs.extent.y <= 0) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer subsurface recombine pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    // 새 SceneColor는 원래와 같은 desc다(extent·형식·1표본 — 32.6.13절, MSAA resolve 선례).
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.extent.x);
    desc.height = static_cast<uint32>(inputs.extent.y);
    desc.format = RendererSceneColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "SceneColor");
    if (!target) {
        return target;
    }

    SubsurfaceRecombineParameters* parameters =
        graph.AllocateParameters<SubsurfaceRecombineParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneColorInput.texture = inputs.sceneColor;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferC.texture = inputs.gbufferC;

    // view 사각형 밖은 clear 값이다(재합성 유무와 관계없이 같다 — 32.6.13절).
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = RendererSceneColorClear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferC, graphics::ResourceAccess::SrvGraphics);

    const SubsurfaceRecombineRecord record{
        opened.resourceMap.Get(),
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
        SubsurfaceRecombinePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(view 사각형이 clear 값으로 남는다 — 그래프마다 Error 한
            // 번).
            if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer subsurface recombine could not bind its "
                                            "resources; the view keeps the clear color");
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
