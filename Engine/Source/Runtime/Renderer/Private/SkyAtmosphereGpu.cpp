#include <Renderer/SkyAtmosphereGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyAtmosphere.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// sky atmosphere LUT·하늘 pass다(Docs/Design/Renderer 28.5절 RS5d2).
namespace rocks::render {

namespace {

TraceScopeName SkyTransmittanceLutPassName("Renderer.SkyTransmittanceLut");
TraceScopeName SkyMultiScatteringLutPassName("Renderer.SkyMultiScatteringLut");
TraceScopeName SkyViewLutPassName("Renderer.SkyViewLut");
TraceScopeName SkyAerialPerspectivePassName("Renderer.SkyAerialPerspective");
TraceScopeName SkyCloudShadowPassName("Renderer.SkyCloudShadow");
TraceScopeName SkyDistantLightLutPassName("Renderer.SkyDistantLightLut");
TraceScopeName SkyAtmospherePassName("Renderer.SkyAtmosphere");
TraceScopeName SkyEmptyVolumePassName("Renderer.SkyEmptyVolume");

// LUT 형식이다(28.5절 — UE 알파 지원 경로, 3채널 UAV 저장을 피한다).
constexpr graphics::PixelFormat SkyLutFormat = graphics::PixelFormat::RGBA16Float;

// LUT CS 타입 이름과 쓰기 대상 이름(SkyAtmosphereLut 순)이다.
constexpr shader::ShaderTypeName SkyLutTypes[SkyAtmosphereLutCount] = {
    SkyTransmittanceLutComputeType, SkyMultiScatteringLutComputeType,
    SkyViewLutComputeType,          SkyAerialPerspectiveVolumeComputeType,
    SkyDistantLightLutComputeType,  SkyCloudShadowComputeType};

constexpr const char* SkyLutTargets[SkyAtmosphereLutCount] = {SkyLutTargetName, SkyLutTargetName,
                                                              SkyLutTargetName, SkyVolumeTargetName,
                                                              SkyLutTargetName, SkyLutTargetName};

// UE 하늘 블렌드다(TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_SourceAlpha> — 안개와 같다).
constexpr graphics::ColorTargetBlend SkyAtmosphereBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    return blend;
}

graphics::PipelineBindingNames SkyLutBindingNames(SkyAtmosphereLut lut) noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = SkyLutTargets[static_cast<uint32>(lut)];
    return names;
}

// pass 람다가 값으로 잡는 기록이다(LUT CS와 하늘 pass 공용).
struct SkyAtmosphereRecord {
    explicit SkyAtmosphereRecord(const SharedConstantBindings& source) noexcept : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    const char* what = "";
    uint32* failures = nullptr;
};

// 묶기 실패를 그래프마다 Error 한 번 남긴다(틀린 값을 조용히 쓰지 않는다 — 그 pass는 아무것도 하지
// 않는다).
bool BindSkyAtmosphere(GraphPassContext& pass, const SkyAtmosphereRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    if (record.bindings.Apply(commands, record.slotMap) &&
        pass.SetParameters(*record.resourceMap, record.parameters)) {
        return true;
    }

    if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
        Log::Error(LogRenderer,
                   "Renderer sky atmosphere {Pass} could not bind its constants or resources; the "
                   "pass does nothing",
                   record.what);
    }

    return false;
}

// LUT 하나의 compute pass를 넣는다. 쓰기 대상 texture는 호출자가 만든다.
Result<void> AddSkyLutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const SkyAtmosphereShaders& opened, SkyAtmosphereLut lut,
                           const SharedConstantBindings& bindings,
                           const SkyAtmosphereSceneLuts& inputs, GraphTexture target,
                           ComputeGroupCount groups, TraceScopeName& name, const char* what,
                           GraphTexture cloudNoise = {}) noexcept {
    const uint32 index = static_cast<uint32>(lut);
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.lutEntries[index];
    request.state.bindings = SkyLutBindingNames(lut);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer sky atmosphere {Pass} pipeline could not be created: {Error}", what,
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    SkyAtmosphereLutParameters* parameters = graph.AllocateParameters<SkyAtmosphereLutParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(target, writeDesc);
    if (parameters == nullptr || !failures || !write) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    if (lut == SkyAtmosphereLut::AerialPerspective) {
        parameters->volumeTarget.view = write.Value();
    } else {
        parameters->lutTarget.view = write.Value();
    }

    // 구름 그림자는 주 view의 구름과 동일한 3D 격자를 쓰고 대기 LUT에는 의존하지 않는다.
    if (lut == SkyAtmosphereLut::CloudShadow) {
        parameters->cloudNoise.texture = cloudNoise;
        accesses.Texture(cloudNoise, graphics::ResourceAccess::SrvCompute);
    } else if (lut != SkyAtmosphereLut::Transmittance) {
        parameters->transmittanceLut.texture = inputs.transmittance;
        accesses.Texture(inputs.transmittance, graphics::ResourceAccess::SrvCompute);
    }

    if (lut == SkyAtmosphereLut::SkyView || lut == SkyAtmosphereLut::AerialPerspective ||
        lut == SkyAtmosphereLut::DistantSkyLight) {
        parameters->multiScatteringLut.texture = inputs.multiScattering;
        accesses.Texture(inputs.multiScattering, graphics::ResourceAccess::SrvCompute);
    }

    SkyAtmosphereRecord record(bindings);
    record.slotMap = opened.lutSlotMaps[index];
    record.resourceMap = opened.lutResourceMaps[index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups = groups;
    record.what = what;
    record.failures = failures.Value();
    auto added = graph.AddPass(name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                               [record](GraphPassContext& pass) noexcept {
                                   pass.Commands().SetPipeline(record.pipeline);
                                   if (!BindSkyAtmosphere(pass, record)) {
                                       return;
                                   }

                                   pass.Commands().Dispatch(record.groups.x, record.groups.y,
                                                            record.groups.z);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphTexture> CreateSkyLut(RenderGraph& graph, uint32 width, uint32 height, uint32 depth,
                                  const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension =
        depth > 1 ? graphics::TextureDimension::Texture3D : graphics::TextureDimension::Texture2D;
    desc.width = width;
    desc.height = height;
    desc.depth = depth;
    desc.format = SkyLutFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

} // namespace

Result<void> OpenSkyAtmosphere(Allocator& allocator, ShaderSet& shaders,
                               const SharedConstantSlotTable& slots,
                               SkyAtmosphereShaders& out) noexcept {
    // 모두 열린 뒤에 out으로 옮긴다(실패하면 out은 그대로다).
    SkyAtmosphereShaders opened;
    const char* reason = nullptr;
    for (uint32 index = 0; index < SkyAtmosphereLutCount; ++index) {
        auto entry = shaders.FindEntry(SkyLutTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            Log::Error(LogRenderer,
                       "Renderer sky atmosphere needs {Type} in the engine shader set (recook the "
                       "engine shaders): {Error}",
                       SkyLutTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer sky atmosphere {Type} shared constant map failed: {Reason}",
                       SkyLutTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<SkyAtmosphereLutParameters>(), stages,
            SkyLutBindingNames(static_cast<SkyAtmosphereLut>(index)), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer sky atmosphere {Type} resource map failed: {Reason}",
                       SkyLutTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        opened.lutEntries[index] = entry.Value();
        opened.lutSlotMaps[index] = slotMap.Value();
        opened.lutResourceMaps[index] = Move(map.Value());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(
            LogRenderer,
            "Renderer sky atmosphere needs FullscreenTriangleVertex in the engine shader set "
            "(recook the engine shaders): {Error}",
            ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const FullscreenPixelType single{
        SkyAtmospherePixelType, shader::ShaderParameterLayoutOf<SkyAtmospherePassParameters>()};
    const FullscreenPixelType msaa{
        SkyAtmosphereMsaaPixelType,
        shader::ShaderParameterLayoutOf<SkyAtmospherePassMsaaParameters>()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, vertex.Value(), single,
                                              msaa, "sky atmosphere pass", opened.pass);
        !pixels) {
        return pixels;
    }

    auto velocity = shaders.FindEntry(SkyCloudVelocityPixelType.hash, shader::NoVertexInputType);
    if (!velocity) {
        Log::Error(LogRenderer,
                   "Missing SkyCloudVelocityPixel (recook the engine shaders): {Error}",
                   ErrorCodeName(velocity.Error()));
        return Result<void>::Failure(velocity.Error());
    }

    if (auto result =
            OpenFullscreenPixelShader(allocator, shaders, slots, vertex.Value(), velocity.Value(),
                                      single.layout, "cloud velocity", opened.cloudVelocity);
        !result) {
        return result;
    }

    opened.vertexEntry = vertex.Value();
    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddSkyCloudShadowPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const SkyAtmosphereShaders& opened,
                                           const SharedConstantBindings& bindings,
                                           GraphTexture noise) noexcept {
    if (noise.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto map = CreateSkyLut(graph, SkyCloudShadowSize, SkyCloudShadowSize, 1, "SkyCloudShadow");
    if (!map) {
        return map;
    }

    const auto groups =
        GroupCountFor(SkyCloudShadowSize, SkyCloudShadowSize, SkyLutGroupSide, SkyLutGroupSide);
    if (auto added =
            AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::CloudShadow, bindings,
                          {}, map.Value(), groups, SkyCloudShadowPassName, "cloud shadow", noise);
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return map;
}

Result<SkyAtmosphereSceneLuts>
AddSkyAtmosphereSceneLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               const SkyAtmosphereShaders& opened,
                               const SharedConstantBindings& bindings) noexcept {
    auto transmittance = CreateSkyLut(graph, SkyTransmittanceLutWidth, SkyTransmittanceLutHeight, 1,
                                      "SkyTransmittanceLut");
    auto multiScattering = CreateSkyLut(graph, SkyMultiScatteringLutSize, SkyMultiScatteringLutSize,
                                        1, "SkyMultiScatteringLut");
    auto distantSkyLight = CreateSkyLut(graph, 1, 1, 1, "SkyDistantLightLut");
    if (!transmittance || !multiScattering || !distantSkyLight) {
        return Result<SkyAtmosphereSceneLuts>::Failure(!transmittance ? transmittance.Error()
                                                       : !multiScattering
                                                           ? multiScattering.Error()
                                                           : distantSkyLight.Error());
    }

    SkyAtmosphereSceneLuts luts{transmittance.Value(), multiScattering.Value(),
                                distantSkyLight.Value()};
    if (auto added =
            AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::Transmittance, bindings,
                          luts, luts.transmittance,
                          GroupCountFor(SkyTransmittanceLutWidth, SkyTransmittanceLutHeight,
                                        SkyLutGroupSide, SkyLutGroupSide),
                          SkyTransmittanceLutPassName, "transmittance LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    if (auto added =
            AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::MultiScattering,
                          bindings, luts, luts.multiScattering,
                          GroupCountFor(SkyMultiScatteringLutSize, SkyMultiScatteringLutSize,
                                        SkyLutGroupSide, SkyLutGroupSide),
                          SkyMultiScatteringLutPassName, "multi-scattering LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    // 먼 하늘빛 LUT는 group 하나(8×8 스레드 = 표본 방향 64)가 1×1을 쓴다.
    if (auto added = AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::DistantSkyLight,
                                   bindings, luts, luts.distantSkyLight, ComputeGroupCount{1, 1, 1},
                                   SkyDistantLightLutPassName, "distant sky light LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    return Result<SkyAtmosphereSceneLuts>::Success(luts);
}

Result<SkyAtmosphereViewLuts>
AddSkyAtmosphereViewLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const SkyAtmosphereShaders& opened,
                              const SkyAtmosphereSceneLuts& sceneLuts,
                              const SharedConstantBindings& bindings) noexcept {
    auto skyView = CreateSkyLut(graph, SkyViewLutWidth, SkyViewLutHeight, 1, "SkyViewLut");
    auto aerialPerspective =
        CreateSkyLut(graph, SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                     SkyAerialPerspectiveLutDepth, "SkyAerialPerspectiveVolume");
    if (!skyView || !aerialPerspective) {
        return Result<SkyAtmosphereViewLuts>::Failure(!skyView ? skyView.Error()
                                                               : aerialPerspective.Error());
    }

    SkyAtmosphereViewLuts luts{skyView.Value(), aerialPerspective.Value()};
    if (auto added = AddSkyLutPass(
            graph, cache, shaders, opened, SkyAtmosphereLut::SkyView, bindings, sceneLuts,
            luts.skyView,
            GroupCountFor(SkyViewLutWidth, SkyViewLutHeight, SkyLutGroupSide, SkyLutGroupSide),
            SkyViewLutPassName, "sky view LUT");
        !added) {
        return Result<SkyAtmosphereViewLuts>::Failure(added.Error());
    }

    if (auto added = AddSkyLutPass(
            graph, cache, shaders, opened, SkyAtmosphereLut::AerialPerspective, bindings, sceneLuts,
            luts.aerialPerspective,
            GroupCountFor(SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                          SkyAerialPerspectiveLutDepth, SkyAerialPerspectiveGroupSide,
                          SkyAerialPerspectiveGroupSide, SkyAerialPerspectiveGroupSide),
            SkyAerialPerspectivePassName, "aerial perspective volume");
        !added) {
        return Result<SkyAtmosphereViewLuts>::Failure(added.Error());
    }

    return Result<SkyAtmosphereViewLuts>::Success(luts);
}

Result<GraphTexture> AddSkyAtmosphereEmptyVolume(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = 1;
    desc.height = 1;
    desc.depth = 1;
    desc.format = SkyLutFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto volume = graph.CreateTexture(desc, "SkyAerialPerspectiveEmpty");
    if (!volume) {
        return Result<GraphTexture>::Failure(volume.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(volume.Value(), writeDesc);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(SkyEmptyVolumePassName, GraphPassKind::Compute, GraphPassFlags::None,
                               accesses, [](GraphPassContext&) noexcept {});
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(volume.Value());
}

Result<GraphTexture> CreateSkyAtmosphereBlackLut(RenderGraph& graph, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = SkyLutFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    const uint16 black[4] = {0, 0, 0, 0};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(black), sizeof(black)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<void> AddSkyAtmospherePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const SkyAtmosphereShaders& opened,
                                  const SkyAtmospherePassInputs& inputs) noexcept {
    if (!opened.pass.single.IsOpen() || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool writeVelocity = inputs.sampleCount == 1 && !inputs.velocity.IsNull();
    const FullscreenPixelShader* pixel =
        writeVelocity ? &opened.cloudVelocity : opened.pass.For(inputs.sampleCount);
    // 렌더러는 표본 수 판정에서 sampleRateShading과 열린 표본별 판을 요구하므로(31.9절 RS8b2) 이
    // Error는 호출 계약 위반에서만 난다(프레임마다 반복되지 않는다).
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer sky atmosphere has no pass shader for {Samples} samples (sample rate "
                   "shading is missing or the count is not 1, 2 or 4); the sky is not drawn",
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
    if (writeVelocity) {
        pipeline.state.colorTargetCount = 2;
        pipeline.state.colorFormats[1] = RendererSceneVelocityFormat;
    }

    SetBlend(pipeline.state, SkyAtmosphereBlend());
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer sky atmosphere pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    // 표본 수에 맞는 파라미터 구조체다(두 구조체는 깊이 텍스처 종류만 다르다).
    const auto fill = [&inputs](auto* parameters) noexcept {
        if (parameters != nullptr) {
            parameters->sceneDepth.texture = inputs.depth;
            parameters->transmittanceLut.texture = inputs.sceneLuts.transmittance;
            parameters->multiScatteringLut.texture = inputs.sceneLuts.multiScattering;
            parameters->skyViewLut.texture = inputs.viewLuts.skyView;
            parameters->aerialPerspectiveVolume.texture = inputs.viewLuts.aerialPerspective;
            // 시스템 텍스처가 없는 view는 구름을 읽지 않는다. 같은 차원의 유효한 SRV를 둔다.
            parameters->cloudNoise.texture =
                inputs.cloudNoise.IsNull() ? inputs.viewLuts.aerialPerspective : inputs.cloudNoise;
        }

        return static_cast<const void*>(parameters);
    };
    const void* parameters =
        inputs.sampleCount == 1 ? fill(graph.AllocateParameters<SkyAtmospherePassParameters>())
                                : fill(graph.AllocateParameters<SkyAtmospherePassMsaaParameters>());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.sceneLuts.transmittance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.sceneLuts.multiScattering, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.viewLuts.skyView, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.viewLuts.aerialPerspective, graphics::ResourceAccess::SrvGraphics);
    if (writeVelocity) {
        GraphColorTarget velocity;
        velocity.texture = inputs.velocity;
        velocity.load = GraphLoadAction::Load;
        accesses.ColorTarget(velocity);
    }

    if (!inputs.cloudNoise.IsNull()) {
        accesses.Texture(inputs.cloudNoise, graphics::ResourceAccess::SrvGraphics);
    }

    SkyAtmosphereRecord record(*inputs.bindings);
    record.slotMap = pixel->slotMap;
    record.resourceMap = pixel->resourceMap.Get();
    record.parameters = parameters;
    record.pipeline = handle.Value();
    record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                         static_cast<float>(inputs.viewRectMin.y),
                                         static_cast<float>(inputs.renderSize.x),
                                         static_cast<float>(inputs.renderSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    record.what = "pass";
    record.failures = failures.Value();
    auto added = graph.AddPass(SkyAtmospherePassName, GraphPassKind::Raster, GraphPassFlags::None,
                               accesses, [record](GraphPassContext& pass) noexcept {
                                   graphics::CommandContext& commands = pass.Commands();
                                   commands.SetPipeline(record.pipeline);
                                   commands.SetViewport(record.viewport);
                                   commands.SetScissor(record.scissor);
                                   if (!BindSkyAtmosphere(pass, record)) {
                                       return;
                                   }

                                   DrawFullscreenTriangle(commands);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
