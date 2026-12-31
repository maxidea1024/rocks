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
#include <Renderer/VolumetricCloudGpu.h>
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
TraceScopeName SkyAerialPerspective360PassName("Renderer.SkyAerialPerspective360");
TraceScopeName SkyDistantLightLutPassName("Renderer.SkyDistantLightLut");
TraceScopeName SkyAtmospherePassName("Renderer.SkyAtmosphere");
TraceScopeName SkyEmptyVolumePassName("Renderer.SkyEmptyVolume");

// LUT 형식이다(28.5절 — UE 알파 지원 경로, 3채널 UAV 저장을 피한다).
constexpr graphics::PixelFormat SkyLutFormat = graphics::PixelFormat::RGBA16Float;

// LUT CS 타입 이름과 쓰기 대상 이름(SkyAtmosphereLut 순)이다.
constexpr shader::ShaderTypeName SkyLutTypes[SkyAtmosphereLutCount] = {
    SkyTransmittanceLutComputeType, SkyMultiScatteringLutComputeType, SkyViewLutComputeType,
    SkyAerialPerspectiveVolumeComputeType, SkyDistantLightLutComputeType};

constexpr const char* SkyLutTargets[SkyAtmosphereLutCount] = {
    SkyLutTargetName, SkyLutTargetName, SkyLutTargetName, SkyVolumeTargetName, SkyLutTargetName};

// 구름 그림자 표본 값 buffer view 이름 자리다(44.5d절 VC4b5 — sky view LUT·AP 볼륨만).
constexpr uint32 SkyLutCloudShadowSamplingSlot = 0;
// 불투명 그림자가 읽는 광원 데이터 buffer view 이름 자리다(53.6절 — view LUT 둘과 하늘 pass).
constexpr uint32 SkyLutOpaqueLightDataSlot = 1;
constexpr uint32 SkyPassOpaqueLightDataSlot = 0;
// 그 광원이 가상 그림자를 쓸 때 읽는 표의 자리다(Docs/Design/VirtualShadows 8.8절).
constexpr uint32 SkyLutOpaqueShadowPagesSlot = 2;
constexpr uint32 SkyPassOpaqueShadowPagesSlot = 1;
constexpr const char* SkyOpaqueLightDataName = "opaqueShadowLightData";
constexpr const char* SkyOpaqueShadowPagesName = "opaqueShadowPages";

// 구름 그림자를 곱하는 LUT인가다(UE SAMPLE_CLOUD_SHADOW 퍼뮤테이션을 켜는 view LUT 둘).
bool SkyLutSamplesCloudShadow(SkyAtmosphereLut lut) noexcept {
    return lut == SkyAtmosphereLut::SkyView || lut == SkyAtmosphereLut::AerialPerspective;
}

graphics::PipelineBindingNames SkyLutBindingNames(SkyAtmosphereLut lut) noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = SkyLutTargets[static_cast<uint32>(lut)];
    // AP CS는 Mie·Rayleigh 분리 볼륨도 쓴다(44.5f절 VC6a2).
    if (lut == SkyAtmosphereLut::AerialPerspective) {
        names.writableTextures[1] = "volumeTargetSeparated";
    }

    if (SkyLutSamplesCloudShadow(lut)) {
        names.bufferViews[SkyLutCloudShadowSamplingSlot] = "cloudShadowSamplingData";
        names.bufferViews[SkyLutOpaqueLightDataSlot] = SkyOpaqueLightDataName;
        names.bufferViews[SkyLutOpaqueShadowPagesSlot] = SkyOpaqueShadowPagesName;
    }

    return names;
}

// 하늘 pass PS의 binding 이름이다(1표본·표본별 판이 같다).
graphics::PipelineBindingNames SkyPassBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[SkyPassOpaqueLightDataSlot] = SkyOpaqueLightDataName;
    names.bufferViews[SkyPassOpaqueShadowPagesSlot] = SkyOpaqueShadowPagesName;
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

// LUT 하나의 compute pass를 넣는다. 쓰기 대상 texture는 호출자가 만든다. cloudShadow는 view LUT
// 둘만 준다(장면 LUT 셋은 null).
Result<void> AddSkyLutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const SkyAtmosphereShaders& opened, SkyAtmosphereLut lut,
                           const SharedConstantBindings& bindings,
                           const SkyAtmosphereSceneLuts& inputs,
                           const SkyAtmosphereCloudShadow* cloudShadow, GraphTexture target,
                           GraphTexture separatedTarget, ComputeGroupCount groups,
                           TraceScopeName& name, const char* what) noexcept {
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
        auto separated = graph.CreateTextureView(separatedTarget, writeDesc);
        if (!separated) {
            return Result<void>::Failure(separated.Error());
        }

        parameters->volumeTargetSeparated.view = separated.Value();
        accesses.TextureView(separated.Value(), graphics::ResourceAccess::UavCompute);
    } else {
        parameters->lutTarget.view = write.Value();
    }

    // transmittance LUT CS는 입력 LUT가 없다(다른 넷은 transmittance, view LUT·먼 하늘빛 LUT는 다중
    // 산란도 읽는다 — UE MULTISCATTERING_APPROX_SAMPLING_ENABLED 1).
    if (lut != SkyAtmosphereLut::Transmittance) {
        parameters->transmittanceLut.texture = inputs.transmittance;
        accesses.Texture(inputs.transmittance, graphics::ResourceAccess::SrvCompute);
    }

    if (lut == SkyAtmosphereLut::SkyView || lut == SkyAtmosphereLut::AerialPerspective ||
        lut == SkyAtmosphereLut::DistantSkyLight) {
        parameters->multiScatteringLut.texture = inputs.multiScattering;
        accesses.Texture(inputs.multiScattering, graphics::ResourceAccess::SrvCompute);
    }

    // view LUT 둘은 대기 광원의 구름 그림자(44.5d절 VC4b5)와 구름 sky AO(44.5e절 VC5b)를 곱한다.
    if (cloudShadow != nullptr) {
        FillCloudShadowMapResources(cloudShadow->maps, parameters->cloudShadowMaps);
        FillCloudSkyAoMapResource(cloudShadow->skyAo, parameters->cloudSkyAoMap);
        parameters->cloudShadowSamplingData.view = cloudShadow->sampling;
        AddCloudShadowMapAccesses(cloudShadow->maps, graphics::ResourceAccess::SrvCompute,
                                  accesses);
        AddCloudSkyAoMapAccess(cloudShadow->maps, cloudShadow->skyAo,
                               graphics::ResourceAccess::SrvCompute, accesses);
        // 불투명 그림자(53.6절)가 읽는 view 광원 데이터와 그림자 atlas다.
        parameters->opaqueShadowLightData.view = cloudShadow->opaqueLightData;
        parameters->opaqueShadowAtlas.texture = cloudShadow->opaqueShadowAtlas;
        parameters->opaqueShadowPages.view = cloudShadow->opaqueVirtualShadows.pages;
        parameters->opaqueShadowPool.texture = cloudShadow->opaqueVirtualShadows.pool;
        DeclareVirtualShadowReads(cloudShadow->opaqueVirtualShadows,
                                  graphics::ResourceAccess::SrvCompute, accesses);
        accesses.BufferView(cloudShadow->sampling, graphics::ResourceAccess::SrvCompute);
        // 360 볼륨은 표본 값 buffer·구름 맵을 자리로 준다(같은 자원을 두 번 선언하지 않는다).
        if (cloudShadow->opaqueLightData != cloudShadow->sampling) {
            accesses.BufferView(cloudShadow->opaqueLightData, graphics::ResourceAccess::SrvCompute);
        }

        if (cloudShadow->opaqueShadowAtlas != cloudShadow->maps[0]) {
            accesses.Texture(cloudShadow->opaqueShadowAtlas, graphics::ResourceAccess::SrvCompute);
        }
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

    const FullscreenPixelType single{SkyAtmospherePixelType,
                                     shader::ShaderParameterLayoutOf<SkyAtmospherePassParameters>(),
                                     SkyPassBindingNames()};
    const FullscreenPixelType msaa{
        SkyAtmosphereMsaaPixelType,
        shader::ShaderParameterLayoutOf<SkyAtmospherePassMsaaParameters>(), SkyPassBindingNames()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, vertex.Value(), single,
                                              msaa, "sky atmosphere pass", opened.pass);
        !pixels) {
        return pixels;
    }

    opened.vertexEntry = vertex.Value();
    out = Move(opened);
    return Result<void>::Success();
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
                          luts, nullptr, luts.transmittance, GraphTexture{},
                          GroupCountFor(SkyTransmittanceLutWidth, SkyTransmittanceLutHeight,
                                        SkyLutGroupSide, SkyLutGroupSide),
                          SkyTransmittanceLutPassName, "transmittance LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    if (auto added =
            AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::MultiScattering,
                          bindings, luts, nullptr, luts.multiScattering, GraphTexture{},
                          GroupCountFor(SkyMultiScatteringLutSize, SkyMultiScatteringLutSize,
                                        SkyLutGroupSide, SkyLutGroupSide),
                          SkyMultiScatteringLutPassName, "multi-scattering LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    // 먼 하늘빛 LUT는 group 하나(8×8 스레드 = 표본 방향 64)가 1×1을 쓴다.
    if (auto added = AddSkyLutPass(graph, cache, shaders, opened, SkyAtmosphereLut::DistantSkyLight,
                                   bindings, luts, nullptr, luts.distantSkyLight, GraphTexture{},
                                   ComputeGroupCount{1, 1, 1}, SkyDistantLightLutPassName,
                                   "distant sky light LUT");
        !added) {
        return Result<SkyAtmosphereSceneLuts>::Failure(added.Error());
    }

    return Result<SkyAtmosphereSceneLuts>::Success(luts);
}

Result<SkyAtmosphereViewLuts> AddSkyAtmosphereViewLutPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SkyAtmosphereShaders& opened, const SkyAtmosphereSceneLuts& sceneLuts,
    const SharedConstantBindings& bindings, const SkyAtmosphereCloudShadow& cloudShadow,
    bool separateMieRayleigh) noexcept {
    if (cloudShadow.maps[0].IsNull() || cloudShadow.maps[1].IsNull() ||
        cloudShadow.skyAo.IsNull() || cloudShadow.sampling.IsNull() ||
        cloudShadow.opaqueLightData.IsNull() || cloudShadow.opaqueShadowAtlas.IsNull() ||
        cloudShadow.opaqueVirtualShadows.pages.IsNull()) {
        Log::Error(LogRenderer, "Renderer sky atmosphere view LUTs need both cloud shadow maps "
                                "and the cloud sky AO map (black when absent), the cloud shadow "
                                "sampling buffer, the light data, the shadow atlas and the "
                                "virtual shadow pages; the view LUTs are not built");
        return Result<SkyAtmosphereViewLuts>::Failure(ErrorCode::InvalidArgument);
    }

    auto skyView = CreateSkyLut(graph, SkyViewLutWidth, SkyViewLutHeight, 1, "SkyViewLut");
    auto aerialPerspective =
        CreateSkyLut(graph, SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                     SkyAerialPerspectiveLutDepth, "SkyAerialPerspectiveVolume");
    // Mie·Rayleigh 분리 볼륨(44.5f절 VC6a2)은 켤 때만 크기를 갖고, 끄면 쓰지 않는 1×1×2 자리다(3D
    // 크기가 2 이상이어야 3D 텍스처라 깊이 2).
    auto aerialPerspectiveSeparated =
        separateMieRayleigh
            ? CreateSkyLut(graph, SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                           SkyAerialPerspectiveSeparatedLutDepth, "SkyAerialPerspectiveSeparated")
            : CreateSkyLut(graph, 1, 1, SkyAerialPerspectiveSeparatedUnusedDepth,
                           "SkyAerialPerspectiveSeparatedUnused");
    if (!skyView || !aerialPerspective || !aerialPerspectiveSeparated) {
        return Result<SkyAtmosphereViewLuts>::Failure(
            !skyView ? skyView.Error()
                     : (!aerialPerspective ? aerialPerspective.Error()
                                           : aerialPerspectiveSeparated.Error()));
    }

    SkyAtmosphereViewLuts luts{skyView.Value(), aerialPerspective.Value(),
                               aerialPerspectiveSeparated.Value()};
    if (auto added = AddSkyLutPass(
            graph, cache, shaders, opened, SkyAtmosphereLut::SkyView, bindings, sceneLuts,
            &cloudShadow, luts.skyView, GraphTexture{},
            GroupCountFor(SkyViewLutWidth, SkyViewLutHeight, SkyLutGroupSide, SkyLutGroupSide),
            SkyViewLutPassName, "sky view LUT");
        !added) {
        return Result<SkyAtmosphereViewLuts>::Failure(added.Error());
    }

    if (auto added = AddSkyLutPass(
            graph, cache, shaders, opened, SkyAtmosphereLut::AerialPerspective, bindings, sceneLuts,
            &cloudShadow, luts.aerialPerspective, luts.aerialPerspectiveSeparated,
            GroupCountFor(SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                          SkyAerialPerspectiveLutDepth, SkyAerialPerspectiveGroupSide,
                          SkyAerialPerspectiveGroupSide, SkyAerialPerspectiveGroupSide),
            SkyAerialPerspectivePassName, "aerial perspective volume");
        !added) {
        return Result<SkyAtmosphereViewLuts>::Failure(added.Error());
    }

    return Result<SkyAtmosphereViewLuts>::Success(luts);
}

Result<GraphTexture> AddSkyAtmosphereAerialPerspective360Pass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SkyAtmosphereShaders& opened, const SkyAtmosphereSceneLuts& sceneLuts,
    const SharedConstantBindings& bindings, const SkyAtmosphereCloudShadow& cloudShadow) noexcept {
    if (cloudShadow.maps[0].IsNull() || cloudShadow.maps[1].IsNull() ||
        cloudShadow.skyAo.IsNull() || cloudShadow.sampling.IsNull()) {
        Log::Error(LogRenderer, "Renderer 360 aerial perspective volume needs both cloud shadow "
                                "maps and the cloud sky AO map (black when absent) and the cloud "
                                "shadow sampling buffer; the volume is not built");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto volume = CreateSkyLut(graph, SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                               SkyAerialPerspectiveLutDepth, "SkyAerialPerspective360Volume");
    // 분리는 없다(UE :1725) — CS가 묶는 분리 출력 자리다.
    auto unused = CreateSkyLut(graph, 1, 1, SkyAerialPerspectiveSeparatedUnusedDepth,
                               "SkyAerialPerspective360SeparatedUnused");
    if (!volume || !unused) {
        return Result<GraphTexture>::Failure(!volume ? volume.Error() : unused.Error());
    }

    // capture에는 불투명 그림자가 없다(53.6절 — 표본 값의 skyOpaqueShadow0·1이 끔이라 셰이더가 읽지
    // 않는다). binding 자리에 이미 묶는 buffer와 맵을 준다.
    SkyAtmosphereCloudShadow resources = cloudShadow;
    resources.opaqueLightData = cloudShadow.sampling;
    resources.opaqueShadowAtlas = cloudShadow.maps[0];
    auto noShadows = CreateEmptyVirtualShadowReads(graph);
    if (!noShadows) {
        return Result<GraphTexture>::Failure(noShadows.Error());
    }

    resources.opaqueVirtualShadows = noShadows.Value();
    if (auto added = AddSkyLutPass(
            graph, cache, shaders, opened, SkyAtmosphereLut::AerialPerspective, bindings, sceneLuts,
            &resources, volume.Value(), unused.Value(),
            GroupCountFor(SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                          SkyAerialPerspectiveLutDepth, SkyAerialPerspectiveGroupSide,
                          SkyAerialPerspectiveGroupSide, SkyAerialPerspectiveGroupSide),
            SkyAerialPerspective360PassName, "360 aerial perspective volume");
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return volume;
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

    // 구름 그림자 맵은 대기 밖 카메라의 직접 ray march가 읽는다(44.5d절 VC4b5 — 없는 광원도 검정
    // 1×1).
    if (inputs.cloudShadowMaps[0].IsNull() || inputs.cloudShadowMaps[1].IsNull() ||
        inputs.cloudSkyAoMap.IsNull() || inputs.opaqueLightData.IsNull() ||
        inputs.opaqueShadowAtlas.IsNull() || inputs.opaqueVirtualShadows.pages.IsNull()) {
        Log::Error(LogRenderer, "Renderer sky atmosphere pass needs both cloud shadow maps and "
                                "the cloud sky AO map (black when absent), the light data, the "
                                "shadow atlas and the virtual shadow pages; the sky is not drawn");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader* pixel = opened.pass.For(inputs.sampleCount);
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
    pipeline.state.bindings = SkyPassBindingNames();
    // UE 하늘 blend(SkyAtmosphereRendering.cpp:2093–2113 — 전파·holdout에 따라 셋, 46.6절
    // HO3)다.
    SetBlend(pipeline.state, EnvironmentAlphaBlendState(inputs.alphaBlend));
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
            FillCloudShadowMapResources(inputs.cloudShadowMaps, parameters->cloudShadowMaps);
            FillCloudSkyAoMapResource(inputs.cloudSkyAoMap, parameters->cloudSkyAoMap);
            parameters->opaqueShadowLightData.view = inputs.opaqueLightData;
            parameters->opaqueShadowAtlas.texture = inputs.opaqueShadowAtlas;
            parameters->opaqueShadowPages.view = inputs.opaqueVirtualShadows.pages;
            parameters->opaqueShadowPool.texture = inputs.opaqueVirtualShadows.pool;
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
        .Texture(inputs.viewLuts.aerialPerspective, graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.opaqueLightData, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.opaqueShadowAtlas, graphics::ResourceAccess::SrvGraphics);
    AddCloudShadowMapAccesses(inputs.cloudShadowMaps, graphics::ResourceAccess::SrvGraphics,
                              accesses);
    DeclareVirtualShadowReads(inputs.opaqueVirtualShadows, graphics::ResourceAccess::SrvGraphics,
                              accesses);
    AddCloudSkyAoMapAccess(inputs.cloudShadowMaps, inputs.cloudSkyAoMap,
                           graphics::ResourceAccess::SrvGraphics, accesses);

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
