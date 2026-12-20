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
    // 표본 수·분리에 맞는 파라미터 구조체(DistortionApplyParameters·DistortionApplyMsaaParameters·
    // DistortionApplyCompositeParameters)다.
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
    // 분리 반투명 합성판인지다(실패 문구).
    bool separated = false;
};

} // namespace

Result<void> OpenDistortion(Allocator& allocator, ShaderSet& shaders,
                            const SharedConstantSlotTable& slots, DistortionShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer distortion needs FullscreenTriangleVertex in the engine shader set "
                   "(recook the engine shaders): {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    DistortionShaders opened;
    opened.vertexEntry = vertex.Value();
    const FullscreenPixelType single{DistortionApplyPixelType,
                                     shader::ShaderParameterLayoutOf<DistortionApplyParameters>()};
    const FullscreenPixelType msaa{
        DistortionApplyMsaaPixelType,
        shader::ShaderParameterLayoutOf<DistortionApplyMsaaParameters>()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, opened.vertexEntry, single,
                                              msaa, "distortion", opened.pixel);
        !pixels) {
        return pixels;
    }

    auto composite =
        shaders.FindEntry(DistortionApplyCompositePixelType.hash, shader::NoVertexInputType);
    if (!composite) {
        Log::Error(LogRenderer,
                   "Renderer distortion needs DistortionApplyCompositePixel in the engine shader "
                   "set (recook the engine shaders): {Error}",
                   ErrorCodeName(composite.Error()));
        return Result<void>::Failure(composite.Error());
    }

    if (auto compositeOpened = OpenFullscreenPixelShader(
            allocator, shaders, slots, opened.vertexEntry, composite.Value(),
            shader::ShaderParameterLayoutOf<DistortionApplyCompositeParameters>(),
            graphics::PipelineBindingNames{}, "distortion composite", opened.composite);
        !compositeOpened) {
        return compositeOpened;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddDistortionApplyPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const DistortionShaders& opened,
                                      const DistortionApplyInputs& inputs) noexcept {
    if (!opened.pixel.single.IsOpen() || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 분리 반투명 입력은 둘 다 있거나 둘 다 없고, 있으면 1표본이다(28.4.1절 RS5c2 — 렌더러 판정
    // StandardTranslucencySeparated가 지키므로 이 Error는 호출 계약 위반에서만 난다).
    const bool separated = !inputs.translucentColor.IsNull();
    if (separated == inputs.translucentTransmittance.IsNull() ||
        (separated && inputs.sampleCount != 1)) {
        Log::Error(LogRenderer,
                   "Renderer distortion got separated translucency inputs it cannot use (color "
                   "{Color}, transmittance {Transmittance}, {Samples} samples); the scene color is "
                   "not refracted",
                   separated, !inputs.translucentTransmittance.IsNull(), inputs.sampleCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader* pixel =
        separated ? (opened.composite.IsOpen() ? &opened.composite : nullptr)
                  : opened.pixel.For(inputs.sampleCount);
    // 렌더러는 표본 수 판정에서 sampleRateShading과 열린 표본별 판을 요구하므로(31.9절 RS8b2) 이
    // Error는 호출 계약 위반에서만 난다(프레임마다 반복되지 않는다).
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer distortion has no apply shader for {Samples} samples (sample rate "
                   "shading is missing or the count is not 1, 2 or 4); the scene color is not "
                   "refracted",
                   inputs.sampleCount);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel->entry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.sampleCount = inputs.sampleCount;
    pipeline.state.blend[0].writeMask = DistortionApplyWriteMask(inputs.preserveAlpha);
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
    copyDesc.sampleCount = inputs.sampleCount;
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
                // 복사가 실패하면 적용 pass가 정의되지 않은 복사본을 읽는다 — 원인을
                // 남긴다(그래프마다 이 pass는 한 번 기록된다).
                auto copied =
                    pass.Commands().CopyTexture(pass.Texture(destination), pass.Texture(source));
                if (!copied) {
                    Log::Error(LogRenderer,
                               "Renderer distortion could not copy the scene color: {Error}",
                               ErrorCodeName(copied.Error()));
                }
            });
        !added) {
        return Result<void>::Failure(added.Error());
    }

    // 표본 수에 맞는 파라미터 구조체다(두 구조체는 텍스처 종류만 다르다).
    const auto fill = [&inputs, destination](auto* parameters) noexcept {
        if (parameters != nullptr) {
            parameters->distortion.texture = inputs.distortion;
            parameters->sceneColorCopy.texture = destination;
        }

        return static_cast<const void*>(parameters);
    };
    const auto fillComposite = [&inputs, &fill](DistortionApplyCompositeParameters* parameters) {
        if (parameters != nullptr) {
            parameters->translucentColor.texture = inputs.translucentColor;
            parameters->translucentTransmittance.texture = inputs.translucentTransmittance;
        }

        return fill(parameters);
    };
    const void* parameters =
        separated ? fillComposite(graph.AllocateParameters<DistortionApplyCompositeParameters>())
        : inputs.sampleCount == 1 ? fill(graph.AllocateParameters<DistortionApplyParameters>())
                                  : fill(graph.AllocateParameters<DistortionApplyMsaaParameters>());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.distortion, graphics::ResourceAccess::SrvGraphics)
        .Texture(destination, graphics::ResourceAccess::SrvGraphics);
    if (separated) {
        accesses.Texture(inputs.translucentColor, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.translucentTransmittance, graphics::ResourceAccess::SrvGraphics);
    }

    DistortionApplyRecord record{
        *inputs.bindings,
        pixel->slotMap,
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
        separated};
    auto added = graph.AddPass(
        DistortionApplyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(SceneColor는 굴절 전 그대로, 분리 반투명이면 반투명도
            // 빠진다 — 그래프마다 Error 한 번).
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    if (record.separated) {
                        Log::Error(LogRenderer,
                                   "Renderer distortion could not bind its constants or "
                                   "resources; the scene color is not refracted and the "
                                   "separated translucency is lost");
                    } else {
                        Log::Error(LogRenderer,
                                   "Renderer distortion could not bind its constants or "
                                   "resources; the scene color is not refracted");
                    }
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
