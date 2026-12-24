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
#include <RendererShaders/RoughRefractionShaderParameters.h>
#include <RendererShaders/RoughRefractionShaderParameters.shaderparams.h>
#include <RendererShaders/RoughRefractionShaderTypes.h>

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
    // 고른 셰이더의 파라미터 구조체다.
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
    // 분리 반투명 합성판인지다(실패 문구).
    bool separated = false;
    // 거친 굴절 판인지와 그 root 상수다(53.10절 FU10).
    bool rough = false;
    RoughRefractionApplyConstants roughConstants{};
};

Result<void> OpenDistortionComposite(Allocator& allocator, ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots, uint32 vertexEntry,
                                     const FullscreenPixelType& type, const char* what,
                                     FullscreenPixelShader& out) noexcept {
    auto entry = shaders.FindEntry(type.type.hash, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer distortion needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   type.type.name, ErrorCodeName(entry.Error()));
        return Result<void>::Failure(entry.Error());
    }

    return OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, entry.Value(),
                                     type.layout, type.bindings, what, out);
}

graphics::SamplerDesc RoughRefractionBackgroundSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Trilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

// 적용 pass의 파라미터를 만든다. 판마다 구조체가 다르고 같은 이름의 칸을 가진다. 자리가 없으면
// null이다.
template <typename Parameters>
const void* MakeDistortionApplyParameters(RenderGraph& graph, const DistortionApplyInputs& inputs,
                                          GraphTexture copy) noexcept {
    Parameters* parameters = graph.AllocateParameters<Parameters>();
    if (parameters == nullptr) {
        return nullptr;
    }

    parameters->distortion.texture = inputs.distortion;
    parameters->sceneColorCopy.texture = copy;
    if constexpr (requires { parameters->refractionBackground; }) {
        parameters->refractionVarianceCoverage.texture = inputs.rough.varianceCoverage;
        parameters->refractionDistance.texture = inputs.rough.distance;
        parameters->refractionBackground.texture = inputs.rough.background;
        parameters->refractionBackground.sampler =
            SamplerOverride::Of(RoughRefractionBackgroundSampler());
        parameters->refractionBlueNoise.texture = inputs.rough.blueNoise;
    }

    if constexpr (requires { parameters->translucentColor; }) {
        parameters->translucentColor.texture = inputs.translucentColor;
        parameters->translucentTransmittance.texture = inputs.translucentTransmittance;
    }

    return parameters;
}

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

    const FullscreenPixelType composite{
        DistortionApplyCompositePixelType,
        shader::ShaderParameterLayoutOf<DistortionApplyCompositeParameters>()};
    if (auto compositeOpened =
            OpenDistortionComposite(allocator, shaders, slots, opened.vertexEntry, composite,
                                    "distortion composite", opened.composite);
        !compositeOpened) {
        return compositeOpened;
    }

    // 거친 굴절 판(53.10절 FU10)이다.
    const FullscreenPixelType roughSingle{
        RoughRefractionApplyPixelType,
        shader::ShaderParameterLayoutOf<RoughRefractionApplyParameters>()};
    const FullscreenPixelType roughMsaa{
        RoughRefractionApplyMsaaPixelType,
        shader::ShaderParameterLayoutOf<RoughRefractionApplyMsaaParameters>()};
    if (auto pixels = OpenSampledFullscreenPixelShaders(allocator, shaders, slots,
                                                        opened.vertexEntry, roughSingle, roughMsaa,
                                                        "rough refraction", opened.roughPixel);
        !pixels) {
        return pixels;
    }

    const FullscreenPixelType roughComposite{
        RoughRefractionApplyCompositePixelType,
        shader::ShaderParameterLayoutOf<RoughRefractionApplyCompositeParameters>()};
    if (auto compositeOpened =
            OpenDistortionComposite(allocator, shaders, slots, opened.vertexEntry, roughComposite,
                                    "rough refraction composite", opened.roughComposite);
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

    const RoughRefractionApplyInputs& roughInputs = inputs.rough;
    const bool rough = !roughInputs.background.IsNull();
    if (rough && (roughInputs.varianceCoverage.IsNull() || roughInputs.distance.IsNull() ||
                  roughInputs.blueNoise.IsNull())) {
        Log::Error(LogRenderer,
                   "Renderer rough refraction has a background but no variance, distance or blue "
                   "noise texture; the scene color is not refracted");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader& composite = rough ? opened.roughComposite : opened.composite;
    const SampledFullscreenPixelShaders& sampled = rough ? opened.roughPixel : opened.pixel;
    const FullscreenPixelShader* pixel =
        separated ? (composite.IsOpen() ? &composite : nullptr) : sampled.For(inputs.sampleCount);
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
    pipeline.state.drawConstantBytes = rough ? sizeof(RoughRefractionApplyConstants) : 0;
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

    using MakeParameters =
        const void* (*)(RenderGraph&, const DistortionApplyInputs&, GraphTexture) noexcept;
    const bool multisampled = inputs.sampleCount > 1;
    MakeParameters make = nullptr;
    if (rough) {
        make = separated ? &MakeDistortionApplyParameters<RoughRefractionApplyCompositeParameters>
               : multisampled ? &MakeDistortionApplyParameters<RoughRefractionApplyMsaaParameters>
                              : &MakeDistortionApplyParameters<RoughRefractionApplyParameters>;
    } else {
        make = separated      ? &MakeDistortionApplyParameters<DistortionApplyCompositeParameters>
               : multisampled ? &MakeDistortionApplyParameters<DistortionApplyMsaaParameters>
                              : &MakeDistortionApplyParameters<DistortionApplyParameters>;
    }

    const void* parameters = make(graph, inputs, destination);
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

    if (rough) {
        accesses.Texture(roughInputs.varianceCoverage, graphics::ResourceAccess::SrvGraphics)
            .Texture(roughInputs.distance, graphics::ResourceAccess::SrvGraphics)
            .Texture(roughInputs.background, graphics::ResourceAccess::SrvGraphics)
            .Texture(roughInputs.blueNoise, graphics::ResourceAccess::SrvGraphics);
    }

    RoughRefractionApplyConstants roughConstants{};
    roughConstants.refractionBlur = {roughInputs.maxMip, roughInputs.dithering, 0.0f, 0.0f};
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
        separated,
        rough,
        roughConstants};
    auto added = graph.AddPass(
        DistortionApplyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(SceneColor는 굴절 전 그대로, 분리 반투명이면 반투명도
            // 빠진다 — 그래프마다 Error 한 번).
            const bool constants =
                !record.rough ||
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.roughConstants))
                    .IsOk();
            if (!constants || !record.bindings.Apply(commands, record.slotMap) ||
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
