#include <Renderer/SubsurfaceRecombineGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/SubsurfaceSeparableLayout.h>

// SubsurfaceProfile 재합성 pass다(Docs/Design/Renderer 32.6.13절 RS9b2b·32.8.5절 RS9b3c).
namespace rocks::render {

namespace {

TraceScopeName SubsurfaceRecombinePassName("Renderer.SubsurfaceRecombine");

// pass 람다가 값으로 잡는 기록이다.
struct SubsurfaceRecombineRecord {
    explicit SubsurfaceRecombineRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SubsurfaceRecombineParameters* parameters = nullptr;
    SubsurfaceRecombineConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

// 산란 결과 샘플러다(UE BilinearBorderSampler — r.SSS.Filter와 무관).
graphics::SamplerDesc SubsurfaceScatterSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Border;
    sampler.addressV = graphics::AddressMode::Border;
    sampler.addressW = graphics::AddressMode::Border;
    sampler.borderColor = graphics::BorderColor::TransparentBlack;
    return sampler;
}

bool KnownRecombineMode(uint32 mode) noexcept {
    return mode == SubsurfaceRecombineModeBypass || mode == SubsurfaceRecombineModeFullRes ||
           mode == SubsurfaceRecombineModeHalfRes;
}

} // namespace

Result<void> OpenSubsurfaceRecombine(Allocator& allocator, ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots,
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

    SubsurfaceRecombineShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto built = OpenFullscreenPixelShader(
            allocator, shaders, slots, opened.vertexEntry, pixel.Value(),
            shader::ShaderParameterLayoutOf<SubsurfaceRecombineParameters>(),
            graphics::PipelineBindingNames{}, "subsurface recombine", opened.pixel);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddSubsurfaceRecombinePass(RenderGraph& graph, PipelineCache& cache,
                                                ShaderSet& shaders,
                                                const SubsurfaceRecombineShaders& opened,
                                                const SubsurfaceRecombineInputs& inputs) noexcept {
    if (!opened.pixel.IsOpen() || inputs.extent.x <= 0 || inputs.extent.y <= 0 ||
        inputs.bindings == nullptr || inputs.sceneColor.IsNull() || inputs.gbufferB.IsNull() ||
        inputs.gbufferC.IsNull() || inputs.gbufferD.IsNull() || inputs.depth.IsNull() ||
        inputs.subsurfaceProfileAtlas.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    if (!KnownRecombineMode(inputs.mode)) {
        Log::Error(LogRenderer, "Renderer subsurface recombine got unknown mode {Mode}",
                   inputs.mode);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const bool scattering = inputs.mode != SubsurfaceRecombineModeBypass;
    if (scattering && (inputs.scatter.IsNull() || inputs.scatterViewport.extent.x <= 0 ||
                       inputs.scatterViewport.extent.y <= 0)) {
        Log::Error(LogRenderer,
                   "Renderer subsurface recombine mode {Mode} needs the scattering result and "
                   "its viewport",
                   inputs.mode);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, RendererSceneColorFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(SubsurfaceRecombineConstants);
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
    uint32* failures = inputs.bindFailures;
    if (failures == nullptr) {
        auto owned = graph.Arena().TryNew<uint32>(0u);
        failures = owned ? owned.Value() : nullptr;
    }

    if (parameters == nullptr || failures == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneColorInput.texture = inputs.sceneColor;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferC.texture = inputs.gbufferC;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
    // Bypass는 산란 결과 자리에 입력 SceneColor를 묶는다(셰이더가 읽지 않는다 — 32.8.5절).
    parameters->subsurfaceScatter.texture = scattering ? inputs.scatter : inputs.sceneColor;
    parameters->subsurfaceScatter.sampler = SamplerOverride::Of(SubsurfaceScatterSampler());

    SubsurfaceRecombineRecord record(*inputs.bindings);
    record.slotMap = opened.pixel.slotMap;
    record.resourceMap = opened.pixel.resourceMap.Get();
    record.parameters = parameters;
    record.constants.controls = {inputs.mode, 0u, 0u, 0u};
    if (scattering) {
        const Vec4d range = SubsurfaceInputBilinearRange(inputs.scatterViewport);
        record.constants.scatterBilinear = {
            static_cast<float>(range.x), static_cast<float>(range.y), static_cast<float>(range.z),
            static_cast<float>(range.w)};
        record.constants.scatterExtent = {
            1.0f / static_cast<float>(inputs.scatterViewport.extent.x),
            1.0f / static_cast<float>(inputs.scatterViewport.extent.y),
            static_cast<float>(inputs.sssScaleX), 0.0f};
    }

    record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                         static_cast<float>(inputs.viewRectMin.y),
                                         static_cast<float>(inputs.renderSize.x),
                                         static_cast<float>(inputs.renderSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    record.pipeline = handle.Value();
    record.failures = failures;

    // view 사각형 밖은 clear 값이다(재합성 유무와 관계없이 같다 — 32.6.13절).
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::Clear;
    color.clear = RendererSceneColorClear;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferC, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvGraphics);
    if (scattering) {
        accesses.Texture(inputs.scatter, graphics::ResourceAccess::SrvGraphics);
    }

    auto added = graph.AddPass(
        SubsurfaceRecombinePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(view 사각형이 clear 값으로 남는다 — 그래프마다 Error 한
            // 번).
            const bool constants =
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                               pass.SetParameters(*record.resourceMap, record.parameters) &&
                               constants;
            if (!bound) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer subsurface recombine could not bind its "
                                            "constants or resources; the view keeps the clear "
                                            "color");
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
