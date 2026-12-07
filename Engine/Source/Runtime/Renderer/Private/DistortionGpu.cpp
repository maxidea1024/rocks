#include <Renderer/DistortionGpu.h>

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

// 굴절 적용 pass다(Docs/Design/Renderer 28.4절 RS5c).
namespace rocks::render {

namespace {

TraceScopeName DistortionCopyPassName("Renderer.DistortionCopy");
TraceScopeName DistortionApplyPassName("Renderer.DistortionApply");

// pass 람다가 값으로 잡는 기록이다.
struct DistortionApplyRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const DistortionApplyParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenDistortion(Allocator& allocator, ShaderSet& shaders,
                            const SharedConstantSlotTable& slots, DistortionShaders& out) noexcept {
    auto pixel = shaders.FindEntry(DistortionApplyPixelType.hash, shader::NoVertexInputType);
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!pixel || !vertex) {
        Log::Error(LogRenderer,
                   "Renderer distortion needs DistortionApplyPixel and FullscreenTriangleVertex in "
                   "the engine shader set (recook the engine shaders): {Error}",
                   ErrorCodeName(!pixel ? pixel.Error() : vertex.Error()));
        return Result<void>::Failure(!pixel ? pixel.Error() : vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer distortion shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<DistortionApplyParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer distortion resource map failed: {Reason}",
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

Result<void> AddDistortionApplyPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const DistortionShaders& opened,
                                      const DistortionApplyInputs& inputs) noexcept {
    if (opened.resourceMap == nullptr || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer distortion pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    // SceneColor 복사본이다(UE는 적용 결과를 새 대상에 쓰고 합친다 — 여기서는 원본을 복사해 둔다).
    graphics::TextureDesc copyDesc;
    copyDesc.width = static_cast<uint32>(inputs.bufferSize.x);
    copyDesc.height = static_cast<uint32>(inputs.bufferSize.y);
    copyDesc.format = RendererSceneColorFormat;
    copyDesc.usage = graphics::TextureUsage::RenderTarget;
    auto copy = graph.CreateTexture(copyDesc, "SceneColorDistortionSource");
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    const GraphTexture source = inputs.sceneColor;
    const GraphTexture destination = copy.Value();
    GraphPassAccesses copyAccesses(graph);
    copyAccesses.Texture(source, graphics::ResourceAccess::CopySource)
        .Texture(destination, graphics::ResourceAccess::CopyDestination);
    if (auto added = graph.AddPass(
            DistortionCopyPassName, GraphPassKind::Copy, GraphPassFlags::None, copyAccesses,
            [source, destination](GraphPassContext& pass) noexcept {
                (void)pass.Commands().CopyTexture(pass.Texture(destination), pass.Texture(source));
            });
        !added) {
        return Result<void>::Failure(added.Error());
    }

    DistortionApplyParameters* parameters = graph.AllocateParameters<DistortionApplyParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->distortion.texture = inputs.distortion;
    parameters->sceneColorCopy.texture = destination;
    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.distortion, graphics::ResourceAccess::SrvGraphics)
        .Texture(destination, graphics::ResourceAccess::SrvGraphics);

    DistortionApplyRecord record{
        *inputs.bindings,
        opened.slotMap,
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
        DistortionApplyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(SceneColor는 굴절 전 그대로 — 그래프마다 Error 한 번).
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer distortion could not bind its constants or "
                                            "resources; the scene color is not refracted");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
