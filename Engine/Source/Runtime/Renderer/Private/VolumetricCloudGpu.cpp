#include <Renderer/VolumetricCloudGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 볼륨 구름 엔진 pass 셋이다(Docs/Design/Renderer 44.5b절 VC2·44.5c절 VC3).
namespace rocks::render {

namespace {

// 그림자 맵 검정 1×1 texel byte 수(RGBA16Float 넷)다.
constexpr usize VolumetricCloudShadowBlackBytes = 8;

TraceScopeName VolumetricCloudDepthPassName("Renderer.VolumetricCloudDepth");
TraceScopeName VolumetricCloudComposePassName("Renderer.VolumetricCloudCompose");
TraceScopeName VolumetricCloudComposeHoldoutPassName("Renderer.VolumetricCloudComposeHoldout");
TraceScopeName VolumetricCloudReconstructPassName("Renderer.VolumetricCloudReconstruct");
TraceScopeName
    VolumetricCloudAerialPerspectivePassName("Renderer.VolumetricCloudAerialPerspective");
TraceScopeName VolumetricCloudFogPassName("Renderer.VolumetricCloudFog");
// 재구성 출력 개수(색·깊이)와 안개 판(44.5f절 VC6h3 — 안개 든 색을 더한다)의 출력 개수다. min/max
// 판(44.5g절 VC8c)은 closest 색을 하나 더 쓴다.
constexpr uint32 VolumetricCloudReconstructTargetCount = 2;
constexpr uint32 VolumetricCloudReconstructFogTargetCount = 3;
constexpr uint32 VolumetricCloudReconstructMaxTargetCount = 4;

// pass 람다가 값으로 잡는 기록이다.
struct VolumetricCloudEngineRecord {
    explicit VolumetricCloudEngineRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    const char* what = nullptr;
    uint32* failures = nullptr;
};

void ExecuteVolumetricCloudEngine(GraphPassContext& pass,
                                  const VolumetricCloudEngineRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!record.bindings.Apply(commands, record.slotMap) ||
        !pass.SetParameters(*record.resourceMap, record.parameters)) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — pass는 그리지 않는다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer volumetric cloud {Pass} could not bind its constants or "
                       "resources; the pass draws nothing",
                       record.what);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

graphics::Viewport VolumetricCloudViewport(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::Viewport{static_cast<float>(origin.x),
                              static_cast<float>(origin.y),
                              static_cast<float>(size.x),
                              static_cast<float>(size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect VolumetricCloudScissor(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
                                 static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
}

bool VolumetricCloudInputsUsable(const VolumetricCloudShaders& opened,
                                 const VolumetricCloudPassInputs& inputs) noexcept {
    return opened.IsOpen() && inputs.bindings != nullptr && !inputs.sceneDepth.IsNull() &&
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && inputs.halfSize.x > 0 &&
           inputs.halfSize.y > 0 && inputs.traceSize.x > 0 && inputs.traceSize.y > 0;
}

Result<void> OpenVolumetricCloudPixel(Allocator& allocator, ShaderSet& shaders,
                                      const SharedConstantSlotTable& slots, uint32 vertexEntry,
                                      shader::ShaderTypeName type,
                                      const shader::ShaderParameterLayout& layout, const char* what,
                                      FullscreenPixelShader& out,
                                      const graphics::PipelineBindingNames& names = {}) noexcept {
    auto pixel = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    return OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, pixel.Value(), layout,
                                     names, what, out);
}

// 합성 PS의 지역 안개 볼륨 buffer view 이름이다(44.5f절 VC6b — height fog pass와 같은 HLSL 이름).
constexpr uint32 VolumetricCloudComposeFogVolumeDataSlot = 0;
constexpr uint32 VolumetricCloudComposeFogVolumeTilesSlot = 1;

graphics::PipelineBindingNames VolumetricCloudComposeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[VolumetricCloudComposeFogVolumeDataSlot] = "localFogVolumeData";
    names.bufferViews[VolumetricCloudComposeFogVolumeTilesSlot] = "localFogVolumeTiles";
    return names;
}

// 구름 위 공중 원근 PS가 불투명 그림자(53.6절)에 읽는 광원 데이터 buffer view 이름이다.
constexpr uint32 VolumetricCloudAerialLightDataSlot = 0;
constexpr uint32 VolumetricCloudAerialShadowPagesSlot = 1;

graphics::PipelineBindingNames VolumetricCloudAerialBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[VolumetricCloudAerialLightDataSlot] = "opaqueShadowLightData";
    names.bufferViews[VolumetricCloudAerialShadowPagesSlot] = "opaqueShadowPages";
    return names;
}

// 합성 파라미터(1표본 판 또는 표본별 판 — 같은 멤버 이름, 44.5f절 VC6g)를 채운다. parameters가
// null(할당 실패)이면 null을 돌려준다.
// cloudSecondary는 min/max 합성(44.5g절 VC8c)만 읽는다(아니면 null).
template <typename Parameters>
const Parameters*
FillVolumetricCloudComposeParameters(Parameters* parameters, GraphTexture sceneDepth,
                                     GraphTexture gbufferB, GraphTexture cloudColor,
                                     GraphTexture cloudDepth, GraphTexture cloudSecondary,
                                     const VolumetricCloudComposeFogInputs& fog) noexcept {
    if (parameters == nullptr) {
        return nullptr;
    }

    parameters->sceneDepth.texture = sceneDepth;
    // GBuffer가 없는 view는 셰이더가 읽지 않으므로(물 판정 1 — 모든 픽셀) 구름 색을 그 자리에
    // 묶는다.
    parameters->gbufferB.texture = gbufferB.IsNull() ? cloudColor : gbufferB;
    parameters->cloudColor.texture = cloudColor;
    parameters->cloudColor.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudDepth.texture = cloudDepth;
    // 늦은 안개의 bilinear 갈래는 앞 깊이도 bilinear로 읽는다(UE SafeSampleVolumetricDepthTexture).
    parameters->cloudDepth.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudSecondary.texture = cloudSecondary;
    parameters->skyDistantLightLut.texture = fog.distantSkyLightLut;
    parameters->volumetricFogIntegrated.texture = fog.volumetricFogIntegrated;
    parameters->localFogVolumeData.view = fog.localFogVolumeData;
    parameters->localFogVolumeTiles.view = fog.localFogVolumeTiles;
    parameters->localFogVolumeSkyIrradiance.texture = fog.localFogVolumeSkyIrradiance;
    return parameters;
}

// 재구성 파라미터(재구성 PS 또는 안개 판 — 같은 멤버 이름, 44.5f절 VC6h3)의 재구성 일곱을 채운다.
// history가 없으면 이번 추적 결과를 그 자리에 묶는다(상수 history 칸 0 — 셰이더가 읽지 않는다).
// closest 둘(44.5g절 VC8c)과 1/2 깊이는 읽는 판만 쓴다(아니면 null이어도 된다).
template <typename Parameters>
void FillVolumetricCloudReconstructParameters(
    Parameters* parameters, const VolumetricCloudReconstructSources& sources) noexcept {
    const bool history = !sources.historyColor.IsNull();
    const SamplerOverride sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->traceColor.texture = sources.traceColor;
    parameters->traceColor.sampler = sampler;
    parameters->traceDepth.texture = sources.traceDepth;
    parameters->traceDepth.sampler = sampler;
    parameters->historyColor.texture = history ? sources.historyColor : sources.traceColor;
    parameters->historyColor.sampler = sampler;
    parameters->historyDepth.texture = history ? sources.historyDepth : sources.traceDepth;
    parameters->historyDepth.sampler = sampler;
    parameters->halfDepth.texture = sources.halfDepth;
    parameters->traceSecondary.texture = sources.traceSecondary;
    parameters->traceSecondary.sampler = sampler;
    parameters->historySecondary.texture =
        history ? sources.historySecondary : sources.traceSecondary;
    parameters->historySecondary.sampler = sampler;
}

bool VolumetricCloudHighQualityInputsUsable(
    const VolumetricCloudShaders& opened, const VolumetricCloudHighQualityInputs& inputs) noexcept {
    const bool sceneOutput = !inputs.sceneColor.IsNull();
    return opened.IsOpen() && inputs.bindings != nullptr && !inputs.cloudColor.IsNull() &&
           !inputs.cloudDepth.IsNull() && inputs.traceSize.x > 0 && inputs.traceSize.y > 0 &&
           inputs.sampleCount > 0 && (sceneOutput || inputs.sampleCount == 1);
}

// 구름 위 pass 하나(AP·안개 — 44.5f절 VC6h1)를 넣는다. accesses에는 pass가 읽는 자원이 이미
// 있고, 여기서 구름 두 텍스처와 출력을 더한다. 장면 색 출력이면 그것을, 아니면 만든 추적 크기
// 결과를 돌려준다.
Result<GraphTexture> AddVolumetricCloudHighQualityPass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const VolumetricCloudShaders& opened, const FullscreenPixelShader& pixel,
    const VolumetricCloudHighQualityInputs& inputs, const void* parameters,
    GraphPassAccesses& accesses, TraceScopeName& name, const char* what,
    const graphics::PipelineBindingNames& names = {}) noexcept {
    using ResultType = Result<GraphTexture>;
    const bool sceneOutput = !inputs.sceneColor.IsNull();
    auto request = FullscreenPipelineRequest(
        shaders, pixel.entry, sceneOutput ? RendererSceneColorFormat : VolumetricCloudColorFormat);
    if (!request) {
        return ResultType::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.bindings = names;
    if (sceneOutput) {
        // 직접 배치 추적과 같은 섞기다(UE BF_One·BF_SourceAlpha, 알파 BF_Zero·BF_SourceAlpha).
        graphics::ColorTargetBlend blend;
        blend.enable = true;
        blend.sourceColor = graphics::BlendFactor::One;
        blend.destinationColor = graphics::BlendFactor::SourceAlpha;
        blend.sourceAlpha = graphics::BlendFactor::Zero;
        blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
        SetBlend(pipeline.state, blend);
        pipeline.state.sampleCount = inputs.sampleCount;
    }

    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud {Pass} pipeline could not be created: {Error}", what,
                   ErrorCodeName(handle.Error()));
        return ResultType::Failure(handle.Error());
    }

    GraphTexture output = inputs.sceneColor;
    if (!sceneOutput) {
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(inputs.traceSize.x);
        desc.height = static_cast<uint32>(inputs.traceSize.y);
        desc.format = VolumetricCloudColorFormat;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto created = graph.CreateTexture(desc, what);
        if (!created) {
            return created;
        }

        output = created.Value();
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget target;
    target.texture = output;
    target.load = sceneOutput ? GraphLoadAction::Load : GraphLoadAction::DontCare;
    accesses.ColorTarget(target)
        .Texture(inputs.cloudColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.cloudDepth, graphics::ResourceAccess::SrvGraphics);
    // 장면 색 출력도 직접 배치 추적과 같은 viewport(원점 0, 추적 크기 = view 크기)다.
    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = pixel.slotMap;
    record.resourceMap = pixel.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(IntVec2(), inputs.traceSize);
    record.scissor = VolumetricCloudScissor(IntVec2(), inputs.traceSize);
    record.pipeline = handle.Value();
    record.what = what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(output);
}

TraceScopeName VolumetricCloudShadowFilterPassName("Renderer.VolumetricCloudShadowFilter");
TraceScopeName VolumetricCloudShadowExpandPassName("Renderer.VolumetricCloudShadowExpand");
TraceScopeName VolumetricCloudSkyAoFilterPassName("Renderer.VolumetricCloudSkyAoFilter");
// 그림자 맵 CS 묶음 크기(8 × 8 — UE와 같다)다.
constexpr uint32 VolumetricCloudShadowGroupSize = 8;

graphics::PipelineBindingNames VolumetricCloudShadowBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "cloudShadowTarget";
    return names;
}

struct VolumetricCloudShadowRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const VolumetricCloudShadowFilterParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    uint32* failures = nullptr;
    // sky AO 필터(44.5e절 VC5b)만 root 상수를 넣는다.
    bool skyAoFilter = false;
    VolumetricCloudSkyAoFilterConstants skyAoConstants{};
};

} // namespace

graphics::SamplerDesc VolumetricCloudSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

void FillCloudShadowMapResources(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                                 CloudShadowMapResources& out) noexcept {
    out.map0.texture = maps[0];
    out.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    out.map1.texture = maps[1];
    out.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
}

void AddCloudShadowMapAccesses(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                               graphics::ResourceAccess access,
                               GraphPassAccesses& accesses) noexcept {
    accesses.Texture(maps[0], access);
    if (maps[1] != maps[0]) {
        accesses.Texture(maps[1], access);
    }
}

void FillCloudSkyAoMapResource(GraphTexture map,
                               GraphTextureParameter<shader::ShaderTexture2D<>>& out) noexcept {
    out.texture = map;
    out.sampler = SamplerOverride::Of(VolumetricCloudSampler());
}

void AddCloudSkyAoMapAccess(const GraphTexture (&maps)[VolumetricCloudShadowMaxLights],
                            GraphTexture skyAo, graphics::ResourceAccess access,
                            GraphPassAccesses& accesses) noexcept {
    if (skyAo != maps[0] && skyAo != maps[1]) {
        accesses.Texture(skyAo, access);
    }
}

Result<GraphTexture> CreateVolumetricCloudShadowBlackTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = VolumetricCloudShadowFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "VolumetricCloudShadowBlack");
    if (!texture) {
        return texture;
    }

    const uint8 black[VolumetricCloudShadowBlackBytes] = {};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0, Span<const uint8>(black, VolumetricCloudShadowBlackBytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<VolumetricCloudTraceTargets>
CreateVolumetricCloudOnTranslucentDummy(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = VolumetricCloudColorFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto color = graph.CreateTexture(desc, "VolumetricCloudOnTranslucentDummyColor");
    if (!color) {
        return Result<VolumetricCloudTraceTargets>::Failure(color.Error());
    }

    // RGBA16Float (0, 0, 0, 1)이다(half 1 = 0x3C00, little-endian).
    const uint8 colorBytes[8] = {0, 0, 0, 0, 0, 0, 0x00, 0x3C};
    if (auto uploaded = graph.UploadTexture(color.Value(), 0, Span<const uint8>(colorBytes, 8));
        !uploaded) {
        return Result<VolumetricCloudTraceTargets>::Failure(uploaded.Error());
    }

    desc.format = VolumetricCloudDepthFormat;
    auto depth = graph.CreateTexture(desc, "VolumetricCloudOnTranslucentDummyDepth");
    if (!depth) {
        return Result<VolumetricCloudTraceTargets>::Failure(depth.Error());
    }

    const uint8 depthBytes[4] = {};
    if (auto uploaded = graph.UploadTexture(depth.Value(), 0, Span<const uint8>(depthBytes, 4));
        !uploaded) {
        return Result<VolumetricCloudTraceTargets>::Failure(uploaded.Error());
    }

    VolumetricCloudTraceTargets targets;
    targets.color = color.Value();
    targets.depth = depth.Value();
    return Result<VolumetricCloudTraceTargets>::Success(targets);
}

Result<void> OpenVolumetricCloud(Allocator& allocator, ShaderSet& shaders,
                                 const SharedConstantSlotTable& slots,
                                 VolumetricCloudShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer volumetric clouds need FullscreenTriangleVertex in the engine shader "
                   "set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    VolumetricCloudShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudDepthDownsamplePixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudDepthDownsampleParameters>(),
            "depth downsample", opened.depthDownsample);
        !built) {
        return built;
    }

    // min/max 깊이 PS 둘(44.5g절 VC8c)은 1/2 깊이와 같은 파라미터 구조체를 쓴다.
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudDepthMinMaxPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudDepthDownsampleParameters>(),
            "depth min max", opened.depthMinMax);
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry,
            VolumetricCloudDepthMinMaxReducePixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudDepthDownsampleParameters>(),
            "depth min max reduce", opened.depthMinMaxReduce);
        !built) {
        return built;
    }

    // 합성은 1표본 PS와 표본별 판(44.5f절 VC6g)을 함께 연다.
    const FullscreenPixelType composeSingle{
        VolumetricCloudComposePixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>(),
        VolumetricCloudComposeBindingNames()};
    const FullscreenPixelType composeMsaa{
        VolumetricCloudComposeMsaaPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeMsaaParameters>(),
        VolumetricCloudComposeBindingNames()};
    if (auto built = OpenSampledFullscreenPixelShaders(allocator, shaders, slots,
                                                       opened.vertexEntry, composeSingle,
                                                       composeMsaa, "compose", opened.compose);
        !built) {
        return built;
    }

    // min/max 합성(44.5g절 VC8c)도 같은 파라미터 구조체의 두 판이다.
    const FullscreenPixelType composeMinMaxSingle{
        VolumetricCloudComposeMinMaxPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>(),
        VolumetricCloudComposeBindingNames()};
    const FullscreenPixelType composeMinMaxMsaa{
        VolumetricCloudComposeMinMaxMsaaPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeMsaaParameters>(),
        VolumetricCloudComposeBindingNames()};
    if (auto built = OpenSampledFullscreenPixelShaders(
            allocator, shaders, slots, opened.vertexEntry, composeMinMaxSingle, composeMinMaxMsaa,
            "compose min max", opened.composeMinMax);
        !built) {
        return built;
    }

    // 한 표본 합성(44.5g절 VC8e1)도 같은 파라미터 구조체의 두 판이다.
    const FullscreenPixelType composeNearestSingle{
        VolumetricCloudComposeNearestPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>(),
        VolumetricCloudComposeBindingNames()};
    const FullscreenPixelType composeNearestMsaa{
        VolumetricCloudComposeNearestMsaaPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeMsaaParameters>(),
        VolumetricCloudComposeBindingNames()};
    if (auto built = OpenSampledFullscreenPixelShaders(
            allocator, shaders, slots, opened.vertexEntry, composeNearestSingle, composeNearestMsaa,
            "compose nearest", opened.composeNearest);
        !built) {
        return built;
    }

    // 덮개 합성(44.5g절 VC8e2)도 같은 파라미터 구조체의 두 판이다.
    const FullscreenPixelType composeHoldoutSingle{
        VolumetricCloudComposeHoldoutPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>(),
        VolumetricCloudComposeBindingNames()};
    const FullscreenPixelType composeHoldoutMsaa{
        VolumetricCloudComposeHoldoutMsaaPixelType,
        shader::ShaderParameterLayoutOf<VolumetricCloudComposeMsaaParameters>(),
        VolumetricCloudComposeBindingNames()};
    if (auto built = OpenSampledFullscreenPixelShaders(
            allocator, shaders, slots, opened.vertexEntry, composeHoldoutSingle, composeHoldoutMsaa,
            "compose holdout", opened.composeHoldout);
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudReconstructPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructParameters>(), "reconstruct",
            opened.reconstruct);
        !built) {
        return built;
    }

    // 재구성 안개 판(44.5f절 VC6h3)은 합성과 같은 지역 안개 볼륨 buffer view 이름을 쓴다.
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudReconstructFogPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructFogParameters>(),
            "reconstruct fog", opened.reconstructFog, VolumetricCloudComposeBindingNames());
        !built) {
        return built;
    }

    // min/max 재구성과 그 안개 판(44.5g절 VC8c)이다.
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry,
            VolumetricCloudReconstructMinMaxPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructParameters>(),
            "reconstruct min max", opened.reconstructMinMax);
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry,
            VolumetricCloudReconstructMinMaxFogPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructFogParameters>(),
            "reconstruct min max fog", opened.reconstructMinMaxFog,
            VolumetricCloudComposeBindingNames());
        !built) {
        return built;
    }

    // Mode 2 재구성과 그 안개 판(44.5g절 VC8e1)이다.
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudReconstructFullPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructParameters>(),
            "reconstruct full", opened.reconstructFull);
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry,
            VolumetricCloudReconstructFullFogPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudReconstructFogParameters>(),
            "reconstruct full fog", opened.reconstructFullFog,
            VolumetricCloudComposeBindingNames());
        !built) {
        return built;
    }

    // 구름 위 고품질 공중 원근·안개 PS(44.5f절 VC6h1)다.
    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry,
            VolumetricCloudAerialPerspectivePixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudAerialPerspectiveParameters>(),
            "aerial perspective", opened.aerialPerspective, VolumetricCloudAerialBindingNames());
        !built) {
        return built;
    }

    if (auto built = OpenVolumetricCloudPixel(
            allocator, shaders, slots, opened.vertexEntry, VolumetricCloudFogPixelType,
            shader::ShaderParameterLayoutOf<VolumetricCloudFogParameters>(), "fog", opened.fog);
        !built) {
        return built;
    }

    // 그림자 맵 CS 둘(44.5d절 VC4)이다. 공유 상수를 쓰지 않는다.
    const shader::ShaderTypeName shadowTypes[VolumetricCloudShadowComputeCount] = {
        VolumetricCloudShadowFilterComputeType, VolumetricCloudShadowTemporalComputeType};
    for (uint32 index = 0; index < VolumetricCloudShadowComputeCount; ++index) {
        auto entry = shaders.FindEntry(shadowTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        const char* reason = nullptr;
        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>(),
            stages, VolumetricCloudShadowBindingNames(), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer volumetric cloud shadow {Type} resource map failed: {Reason}",
                       shadowTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        opened.shadowEntries[index] = entry.Value();
        opened.shadowMaps[index] = Move(map.Value());
    }

    // sky AO 필터 CS(44.5e절 VC5b)다. 공유 상수를 쓰지 않고 root 상수 하나를 쓴다.
    auto skyAoEntry =
        shaders.FindEntry(VolumetricCloudSkyAoFilterComputeType.hash, shader::NoVertexInputType);
    if (!skyAoEntry) {
        return Result<void>::Failure(skyAoEntry.Error());
    }

    const shader::ShaderBindingLayout* skyAoStages[] = {shaders.BindingLayout(skyAoEntry.Value())};
    const char* skyAoReason = nullptr;
    auto skyAoResourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>(),
        skyAoStages, VolumetricCloudShadowBindingNames(), &skyAoReason);
    if (!skyAoResourceMap) {
        Log::Error(LogRenderer, "Renderer volumetric cloud {Type} resource map failed: {Reason}",
                   VolumetricCloudSkyAoFilterComputeType.name,
                   skyAoReason != nullptr ? skyAoReason : "no reason");
        return Result<void>::Failure(skyAoResourceMap.Error());
    }

    auto skyAoMap =
        UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(skyAoResourceMap.Value()));
    if (!skyAoMap) {
        return Result<void>::Failure(skyAoMap.Error());
    }

    opened.skyAoFilterEntry = skyAoEntry.Value();
    opened.skyAoFilterMap = Move(skyAoMap.Value());
    out = Move(opened);
    return Result<void>::Success();
}

namespace {

// 그림자·sky AO 맵 CS pass 하나다(44.5d절 VC4·44.5e절 VC5b): 출력(outputSize, 저장소)을 만들고
// 원본·대상을 묶어 dispatch한다. skyAo가 있으면 그 root 상수를 넣는다.
Result<GraphTexture>
AddCloudMapComputePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
                       const ShaderResourceMap* resourceMap, GraphTexture source,
                       const IntVec2& outputSize, const char* outputName, TraceScopeName& passName,
                       const VolumetricCloudSkyAoFilterConstants* skyAo) noexcept {
    using ResultType = Result<GraphTexture>;
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.bindings = VolumetricCloudShadowBindingNames();
    if (skyAo != nullptr) {
        request.state.drawConstantBytes = sizeof(VolumetricCloudSkyAoFilterConstants);
    }

    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud {Output} pipeline could not be created: {Error}",
                   outputName, ErrorCodeName(pipeline.Error()));
        return ResultType::Failure(pipeline.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(outputSize.x);
    desc.height = static_cast<uint32>(outputSize.y);
    desc.format = VolumetricCloudShadowFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto output = graph.CreateTexture(desc, outputName);
    if (!output) {
        return ResultType::Failure(output.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(output.Value(), viewDesc);
    auto* parameters = graph.AllocateParameters<VolumetricCloudShadowFilterParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!write || parameters == nullptr || !failures) {
        return ResultType::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->cloudShadowSource.texture = source;
    if (skyAo != nullptr) {
        // sky AO 필터는 원본을 bilinear·clamp로 읽는다(UE SamplerLinearClamp).
        parameters->cloudShadowSource.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    }

    parameters->cloudShadowTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>(), parameters,
            resourceMap);
        !collected) {
        return ResultType::Failure(collected.Error());
    }

    VolumetricCloudShadowRecord record;
    record.resourceMap = resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups =
        ComputeGroupCount{(static_cast<uint32>(outputSize.x) + VolumetricCloudShadowGroupSize - 1) /
                              VolumetricCloudShadowGroupSize,
                          (static_cast<uint32>(outputSize.y) + VolumetricCloudShadowGroupSize - 1) /
                              VolumetricCloudShadowGroupSize,
                          1};
    record.failures = failures.Value();
    if (skyAo != nullptr) {
        record.skyAoFilter = true;
        record.skyAoConstants = *skyAo;
    }

    auto added = graph.AddPass(
        passName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(record.pipeline);
            const bool bound =
                context.SetParameters(*record.resourceMap, record.parameters) &&
                (!record.skyAoFilter ||
                 commands.SetDrawConstants(graphics::DrawConstantBytes(record.skyAoConstants)));
            if (!bound) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 지우지 않은 값이다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer volumetric cloud shadow map pass could not bind its "
                               "resources; the shadow map is undefined this frame");
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(output.Value());
}

} // namespace

Result<GraphTexture> AddVolumetricCloudShadowComputePass(RenderGraph& graph, PipelineCache& cache,
                                                         ShaderSet& shaders,
                                                         const VolumetricCloudShaders& opened,
                                                         VolumetricCloudShadowCompute kind,
                                                         GraphTexture source,
                                                         const IntVec2& outputSize) noexcept {
    const uint32 index = static_cast<uint32>(kind);
    if (!opened.IsOpen() || source.IsNull() || outputSize.x <= 0 || outputSize.y <= 0) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const bool filter = kind == VolumetricCloudShadowCompute::Filter;
    return AddCloudMapComputePass(
        graph, cache, shaders, opened.shadowEntries[index], opened.shadowMaps[index].Get(), source,
        outputSize, filter ? "VolumetricCloudShadowFiltered" : "VolumetricCloudShadowExpanded",
        filter ? VolumetricCloudShadowFilterPassName : VolumetricCloudShadowExpandPassName,
        nullptr);
}

Result<GraphTexture>
AddVolumetricCloudSkyAoFilterPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened, GraphTexture source,
                                  uint32 size,
                                  const VolumetricCloudSkyAoFilterConstants& constants) noexcept {
    if (!opened.IsOpen() || source.IsNull() || size == 0) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud sky AO filter needs open shaders, a source map and a "
                   "nonzero size (size {Size}); the frame fails",
                   size);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 outputSize(static_cast<int32>(size), static_cast<int32>(size));
    return AddCloudMapComputePass(
        graph, cache, shaders, opened.skyAoFilterEntry, opened.skyAoFilterMap.Get(), source,
        outputSize, "VolumetricCloudSkyAoFiltered", VolumetricCloudSkyAoFilterPassName, &constants);
}

namespace {

// 깊이 축소 PS 하나(1/2 checkerboard·1/2 min/max·1/4 min/max)의 pass를 넣는다. minMaxSource가
// null이면 장면 깊이(inputs.sceneDepth)를, 아니면 그 1/2 min/max를 읽는다.
Result<GraphTexture> AddVolumetricCloudDepthReducePass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const VolumetricCloudShaders& opened, const VolumetricCloudPassInputs& inputs,
    const FullscreenPixelShader& pixel, graphics::PixelFormat format, IntVec2 size,
    GraphTexture minMaxSource, const char* debugName, const char* what) noexcept {
    auto request = FullscreenPipelineRequest(shaders, pixel.entry, format);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud {Pass} pipeline could not be created: {Error}", what,
                   ErrorCodeName(handle.Error()));
        return Result<GraphTexture>::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, debugName);
    auto* parameters = graph.AllocateParameters<VolumetricCloudDepthDownsampleParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!target || parameters == nullptr || !failures) {
        return Result<GraphTexture>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    const GraphTexture read = minMaxSource.IsNull() ? inputs.sceneDepth : minMaxSource;
    parameters->sceneDepth.texture = inputs.sceneDepth;
    parameters->minMaxDepth.texture = minMaxSource;
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::DontCare;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(read, graphics::ResourceAccess::SrvGraphics);
    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = pixel.slotMap;
    record.resourceMap = pixel.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(IntVec2(), size);
    record.scissor = VolumetricCloudScissor(IntVec2(), size);
    record.pipeline = handle.Value();
    record.what = what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        VolumetricCloudDepthPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(target.Value());
}

} // namespace

Result<GraphTexture>
AddVolumetricCloudDepthDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const VolumetricCloudShaders& opened,
                                      const VolumetricCloudPassInputs& inputs) noexcept {
    if (!VolumetricCloudInputsUsable(opened, inputs)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    return AddVolumetricCloudDepthReducePass(graph, cache, shaders, opened, inputs,
                                             opened.depthDownsample, VolumetricCloudHalfDepthFormat,
                                             inputs.halfSize, GraphTexture(),
                                             "VolumetricCloudHalfDepth", "depth downsample");
}

Result<GraphTexture>
AddVolumetricCloudDepthMinMaxPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VolumetricCloudShaders& opened,
                                    const VolumetricCloudPassInputs& inputs) noexcept {
    if (!VolumetricCloudInputsUsable(opened, inputs)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto half = AddVolumetricCloudDepthReducePass(
        graph, cache, shaders, opened, inputs, opened.depthMinMax,
        VolumetricCloudSceneDepthMinMaxFormat, inputs.halfSize, GraphTexture(),
        "VolumetricCloudHalfDepthMinMax", "depth min max");
    if (!half) {
        return half;
    }

    return AddVolumetricCloudDepthReducePass(
        graph, cache, shaders, opened, inputs, opened.depthMinMaxReduce,
        VolumetricCloudSceneDepthMinMaxFormat, inputs.traceSize, half.Value(),
        "VolumetricCloudQuarterDepthMinMax", "depth min max reduce");
}

Result<VolumetricCloudTraceTargets>
AddVolumetricCloudReconstructPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricCloudShaders& opened,
                                  const VolumetricCloudPassInputs& inputs,
                                  const VolumetricCloudReconstructSources& sources,
                                  const VolumetricCloudComposeFogInputs* fog) noexcept {
    using ResultType = Result<VolumetricCloudTraceTargets>;
    // min/max 재구성(44.5g절 VC8c)은 closest 결과를 더 읽고 1/2 깊이는 읽지 않는다. Mode 2
    // 판(44.5g절 VC8e1)도 1/2 깊이를 읽지 않고 min/max 갈래가 없다.
    const bool minMax = !sources.traceSecondary.IsNull();
    const bool full = inputs.renderTargetMode == 2;
    const bool readsHalfDepth = !minMax && !full;
    if (!VolumetricCloudInputsUsable(opened, inputs) || sources.traceColor.IsNull() ||
        sources.traceDepth.IsNull() || (readsHalfDepth && sources.halfDepth.IsNull()) ||
        (full && minMax) || sources.historyColor.IsNull() != sources.historyDepth.IsNull() ||
        (minMax && sources.historyColor.IsNull() != sources.historySecondary.IsNull()) ||
        (fog != nullptr &&
         (fog->distantSkyLightLut.IsNull() || fog->volumetricFogIntegrated.IsNull() ||
          fog->localFogVolumeData.IsNull() || fog->localFogVolumeTiles.IsNull() ||
          fog->localFogVolumeSkyIrradiance.IsNull()))) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 안개 판(44.5f절 VC6h3)은 마지막 RT에 안개 든 색을 더 쓰고, min/max 판은 RT1 깊이가 넷이고
    // RT2에 closest 색을 더 쓴다.
    const FullscreenPixelShader& pixel =
        minMax ? (fog != nullptr ? opened.reconstructMinMaxFog : opened.reconstructMinMax)
        : full ? (fog != nullptr ? opened.reconstructFullFog : opened.reconstructFull)
               : (fog != nullptr ? opened.reconstructFog : opened.reconstruct);
    const uint32 targetCount = (fog != nullptr ? VolumetricCloudReconstructFogTargetCount
                                               : VolumetricCloudReconstructTargetCount) +
                               (minMax ? 1u : 0u);
    const graphics::PixelFormat depthFormat =
        minMax ? VolumetricCloudTraceMinMaxDepthFormat : VolumetricCloudDepthFormat;
    auto request = FullscreenPipelineRequest(shaders, pixel.entry, VolumetricCloudColorFormat);
    if (!request) {
        return ResultType::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.colorTargetCount = targetCount;
    pipeline.state.colorFormats[1] = depthFormat;
    for (uint32 index = 2; index < targetCount; ++index) {
        pipeline.state.colorFormats[index] = VolumetricCloudColorFormat;
    }

    if (fog != nullptr) {
        pipeline.state.bindings = VolumetricCloudComposeBindingNames();
    }

    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud reconstruct pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return ResultType::Failure(handle.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.halfSize.x);
    desc.height = static_cast<uint32>(inputs.halfSize.y);
    desc.format = VolumetricCloudColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto color = graph.CreateTexture(desc, "VolumetricCloudReconstructColor");
    GraphTexture secondary;
    if (minMax) {
        auto created = graph.CreateTexture(desc, "VolumetricCloudReconstructSecondary");
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        secondary = created.Value();
    }

    desc.format = depthFormat;
    auto depth = graph.CreateTexture(desc, "VolumetricCloudReconstructDepth");
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!color || !depth || !failures) {
        return ResultType::Failure(!color   ? color.Error()
                                   : !depth ? depth.Error()
                                            : ErrorCode::OutOfMemory);
    }

    GraphTexture fogged;
    const void* parameters = nullptr;
    if (fog != nullptr) {
        desc.format = VolumetricCloudColorFormat;
        auto created = graph.CreateTexture(desc, "VolumetricCloudReconstructForCloudOnTranslucent");
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        fogged = created.Value();
        auto* fogParameters = graph.AllocateParameters<VolumetricCloudReconstructFogParameters>();
        if (fogParameters != nullptr) {
            FillVolumetricCloudReconstructParameters(fogParameters, sources);
            fogParameters->skyDistantLightLut.texture = fog->distantSkyLightLut;
            fogParameters->volumetricFogIntegrated.texture = fog->volumetricFogIntegrated;
            fogParameters->localFogVolumeData.view = fog->localFogVolumeData;
            fogParameters->localFogVolumeTiles.view = fog->localFogVolumeTiles;
            fogParameters->localFogVolumeSkyIrradiance.texture = fog->localFogVolumeSkyIrradiance;
        }

        parameters = fogParameters;
    } else {
        auto* plain = graph.AllocateParameters<VolumetricCloudReconstructParameters>();
        if (plain != nullptr) {
            FillVolumetricCloudReconstructParameters(plain, sources);
        }

        parameters = plain;
    }

    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const bool history = !sources.historyColor.IsNull();
    GraphPassAccesses accesses(graph);
    GraphTexture outputs[VolumetricCloudReconstructMaxTargetCount] = {color.Value(), depth.Value()};
    uint32 outputCount = 2;
    if (minMax) {
        outputs[outputCount++] = secondary;
    }

    if (fog != nullptr) {
        outputs[outputCount++] = fogged;
    }

    for (uint32 index = 0; index < targetCount; ++index) {
        GraphColorTarget target;
        target.texture = outputs[index];
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
    }

    accesses.Texture(sources.traceColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(sources.traceDepth, graphics::ResourceAccess::SrvGraphics);
    if (minMax) {
        accesses.Texture(sources.traceSecondary, graphics::ResourceAccess::SrvGraphics);
    } else if (readsHalfDepth) {
        accesses.Texture(sources.halfDepth, graphics::ResourceAccess::SrvGraphics);
    }

    if (history) {
        accesses.Texture(sources.historyColor, graphics::ResourceAccess::SrvGraphics)
            .Texture(sources.historyDepth, graphics::ResourceAccess::SrvGraphics);
        if (minMax) {
            accesses.Texture(sources.historySecondary, graphics::ResourceAccess::SrvGraphics);
        }
    }

    if (fog != nullptr) {
        accesses.Texture(fog->distantSkyLightLut, graphics::ResourceAccess::SrvGraphics)
            .Texture(fog->volumetricFogIntegrated, graphics::ResourceAccess::SrvGraphics)
            .Texture(fog->localFogVolumeSkyIrradiance, graphics::ResourceAccess::SrvGraphics)
            .BufferView(fog->localFogVolumeData, graphics::ResourceAccess::SrvGraphics)
            .BufferView(fog->localFogVolumeTiles, graphics::ResourceAccess::SrvGraphics);
    }

    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = pixel.slotMap;
    record.resourceMap = pixel.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(IntVec2(), inputs.halfSize);
    record.scissor = VolumetricCloudScissor(IntVec2(), inputs.halfSize);
    record.pipeline = handle.Value();
    record.what = "reconstruct";
    record.failures = failures.Value();
    auto added = graph.AddPass(
        VolumetricCloudReconstructPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    VolumetricCloudTraceTargets targets;
    targets.color = color.Value();
    targets.depth = depth.Value();
    targets.fogged = fogged;
    targets.secondary = secondary;
    return ResultType::Success(targets);
}

Result<GraphTexture> AddVolumetricCloudAerialPerspectivePass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const VolumetricCloudShaders& opened, const VolumetricCloudHighQualityInputs& inputs,
    const VolumetricCloudAerialPerspectiveResources& resources) noexcept {
    if (!VolumetricCloudHighQualityInputsUsable(opened, inputs) ||
        resources.transmittanceLut.IsNull() || resources.multiScatteringLut.IsNull() ||
        resources.cloudShadowMaps[0].IsNull() || resources.cloudShadowMaps[1].IsNull() ||
        resources.cloudSkyAoMap.IsNull() || resources.opaqueLightData.IsNull() ||
        resources.opaqueShadowAtlas.IsNull() || resources.opaqueVirtualShadows.pages.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = graph.AllocateParameters<VolumetricCloudAerialPerspectiveParameters>();
    GraphPassAccesses accesses(graph);
    if (parameters != nullptr) {
        parameters->cloudColor.texture = inputs.cloudColor;
        parameters->cloudDepth.texture = inputs.cloudDepth;
        parameters->transmittanceLut.texture = resources.transmittanceLut;
        parameters->multiScatteringLut.texture = resources.multiScatteringLut;
        FillCloudShadowMapResources(resources.cloudShadowMaps, parameters->cloudShadowMaps);
        FillCloudSkyAoMapResource(resources.cloudSkyAoMap, parameters->cloudSkyAoMap);
        parameters->opaqueShadowLightData.view = resources.opaqueLightData;
        parameters->opaqueShadowAtlas.texture = resources.opaqueShadowAtlas;
        parameters->opaqueShadowPages.view = resources.opaqueVirtualShadows.pages;
        parameters->opaqueShadowPool.texture = resources.opaqueVirtualShadows.pool;
        DeclareVirtualShadowReads(resources.opaqueVirtualShadows,
                                  graphics::ResourceAccess::SrvGraphics, accesses);
        accesses.Texture(resources.transmittanceLut, graphics::ResourceAccess::SrvGraphics)
            .Texture(resources.multiScatteringLut, graphics::ResourceAccess::SrvGraphics)
            .BufferView(resources.opaqueLightData, graphics::ResourceAccess::SrvGraphics)
            .Texture(resources.opaqueShadowAtlas, graphics::ResourceAccess::SrvGraphics);
        AddCloudShadowMapAccesses(resources.cloudShadowMaps, graphics::ResourceAccess::SrvGraphics,
                                  accesses);
        AddCloudSkyAoMapAccess(resources.cloudShadowMaps, resources.cloudSkyAoMap,
                               graphics::ResourceAccess::SrvGraphics, accesses);
    }

    return AddVolumetricCloudHighQualityPass(
        graph, cache, shaders, opened, opened.aerialPerspective, inputs, parameters, accesses,
        VolumetricCloudAerialPerspectivePassName, "VolumetricCloudAerialPerspective",
        VolumetricCloudAerialBindingNames());
}

Result<GraphTexture>
AddVolumetricCloudFogPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const VolumetricCloudShaders& opened,
                          const VolumetricCloudHighQualityInputs& inputs,
                          const VolumetricCloudFogResources& resources) noexcept {
    if (!VolumetricCloudHighQualityInputsUsable(opened, inputs) ||
        resources.distantSkyLightLut.IsNull() || resources.volumetricFogIntegrated.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = graph.AllocateParameters<VolumetricCloudFogParameters>();
    GraphPassAccesses accesses(graph);
    if (parameters != nullptr) {
        parameters->cloudColor.texture = inputs.cloudColor;
        parameters->cloudDepth.texture = inputs.cloudDepth;
        parameters->skyDistantLightLut.texture = resources.distantSkyLightLut;
        parameters->volumetricFogIntegrated.texture = resources.volumetricFogIntegrated;
        accesses.Texture(resources.distantSkyLightLut, graphics::ResourceAccess::SrvGraphics)
            .Texture(resources.volumetricFogIntegrated, graphics::ResourceAccess::SrvGraphics);
    }

    return AddVolumetricCloudHighQualityPass(graph, cache, shaders, opened, opened.fog, inputs,
                                             parameters, accesses, VolumetricCloudFogPassName,
                                             "VolumetricCloudFog");
}

namespace {

// 합성 pass 본문이다: 장면 합성과 덮개 합성(holdout 참 — 44.5g절 VC8e2, cloudColor 자리가 덮개)이
// 같은 파라미터·자원·viewport를 쓰고 PS·blend·이름만 다르다.
Result<void> AddVolumetricCloudComposeShaded(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders,
                                             const VolumetricCloudShaders& opened,
                                             const VolumetricCloudPassInputs& inputs,
                                             GraphTexture cloudColor, GraphTexture cloudDepth,
                                             const VolumetricCloudComposeFogInputs& fog,
                                             GraphTexture cloudSecondary, bool holdout) noexcept {
    const bool msaa = inputs.sampleCount > 1;
    // min/max 합성(44.5g절 VC8c — MSAA와 독립)과 한 표본 합성(44.5g절 VC8e1 — Mode 2·3)이다.
    const bool minMax = !cloudSecondary.IsNull();
    const bool nearest = inputs.renderTargetMode >= 2;
    if (!VolumetricCloudInputsUsable(opened, inputs) || inputs.sceneColor.IsNull() ||
        (nearest && minMax) || (holdout && (minMax || inputs.renderTargetMode != 3)) ||
        cloudColor.IsNull() || cloudDepth.IsNull() || fog.distantSkyLightLut.IsNull() ||
        fog.volumetricFogIntegrated.IsNull() || fog.localFogVolumeData.IsNull() ||
        fog.localFogVolumeTiles.IsNull() || fog.localFogVolumeSkyIrradiance.IsNull() ||
        inputs.sampleCount == 0 || (msaa && inputs.sceneDepthMsaa.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SampledFullscreenPixelShaders& pixels = holdout   ? opened.composeHoldout
                                                  : minMax  ? opened.composeMinMax
                                                  : nearest ? opened.composeNearest
                                                            : opened.compose;
    const FullscreenPixelShader* pixel = pixels.For(inputs.sampleCount);
    // 렌더러는 표본 수 판정에서 열린 표본별 판을 요구하므로(44.5f절 VC6g) 이 Error는 호출 계약
    // 위반에서만 난다.
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud compose has no shader for {Samples} samples (sample "
                   "rate shading is missing or the count is not 1, 2 or 4); the clouds are not "
                   "composed",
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
    // 지역 안개 볼륨 buffer view 이름(44.5f절 VC6b — 셰이더 자원 지도와 같은 자리)이다.
    pipeline.state.bindings = VolumetricCloudComposeBindingNames();
    // 장면 색 = 장면 색 × 투과율 + 휘도다. 전파 view는 알파도 a × 투과율이다(44.5f절 VC6i — UE
    // CW_RGBA·알파 BF_Zero·BF_SourceAlpha, 아니면 CW_RGB). 덮개 합성은 알파 += 덮개다(VC8e2).
    SetBlend(pipeline.state, holdout ? VolumetricCloudHoldoutComposeBlend()
                                     : VolumetricCloudComposeBlendFor(inputs.viewFlags));
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud compose pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    const GraphTexture composeDepth = msaa ? inputs.sceneDepthMsaa : inputs.sceneDepth;
    const void* parameters = nullptr;
    if (msaa) {
        parameters = FillVolumetricCloudComposeParameters(
            graph.AllocateParameters<VolumetricCloudComposeMsaaParameters>(), composeDepth,
            inputs.gbufferB, cloudColor, cloudDepth, cloudSecondary, fog);
    } else {
        parameters = FillVolumetricCloudComposeParameters(
            graph.AllocateParameters<VolumetricCloudComposeParameters>(), composeDepth,
            inputs.gbufferB, cloudColor, cloudDepth, cloudSecondary, fog);
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(composeDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(cloudColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(cloudDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(fog.distantSkyLightLut, graphics::ResourceAccess::SrvGraphics)
        .Texture(fog.volumetricFogIntegrated, graphics::ResourceAccess::SrvGraphics)
        .Texture(fog.localFogVolumeSkyIrradiance, graphics::ResourceAccess::SrvGraphics)
        .BufferView(fog.localFogVolumeData, graphics::ResourceAccess::SrvGraphics)
        .BufferView(fog.localFogVolumeTiles, graphics::ResourceAccess::SrvGraphics);
    if (minMax) {
        accesses.Texture(cloudSecondary, graphics::ResourceAccess::SrvGraphics);
    }

    if (!inputs.gbufferB.IsNull()) {
        accesses.Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics);
    }

    VolumetricCloudEngineRecord record(*inputs.bindings);
    record.slotMap = pixel->slotMap;
    record.resourceMap = pixel->resourceMap.Get();
    record.parameters = parameters;
    record.viewport = VolumetricCloudViewport(inputs.viewRectMin, inputs.renderSize);
    record.scissor = VolumetricCloudScissor(inputs.viewRectMin, inputs.renderSize);
    record.pipeline = handle.Value();
    record.what = holdout ? "compose holdout" : "compose";
    record.failures = failures.Value();
    auto added = graph.AddPass(
        holdout ? VolumetricCloudComposeHoldoutPassName : VolumetricCloudComposePassName,
        GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumetricCloudEngine(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<void> AddVolumetricCloudComposePass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const VolumetricCloudShaders& opened,
                                           const VolumetricCloudPassInputs& inputs,
                                           GraphTexture cloudColor, GraphTexture cloudDepth,
                                           const VolumetricCloudComposeFogInputs& fog,
                                           GraphTexture cloudSecondary) noexcept {
    return AddVolumetricCloudComposeShaded(graph, cache, shaders, opened, inputs, cloudColor,
                                           cloudDepth, fog, cloudSecondary, false);
}

Result<void>
AddVolumetricCloudComposeHoldoutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const VolumetricCloudShaders& opened,
                                     const VolumetricCloudPassInputs& inputs, GraphTexture holdout,
                                     GraphTexture cloudDepth,
                                     const VolumetricCloudComposeFogInputs& fog) noexcept {
    return AddVolumetricCloudComposeShaded(graph, cache, shaders, opened, inputs, holdout,
                                           cloudDepth, fog, GraphTexture{}, true);
}

} // namespace rocks::render
