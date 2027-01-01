#include <Renderer/VolumetricFogGpu.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <Renderer/VolumetricCloudGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "PostPassHelpers.h"

// 볼륨 안개 pass 셋이다(Docs/Design/Renderer 40.5b절 VF2 — UE VolumetricFog.cpp
// ComputeVolumetricFog).
namespace rocks::render {

namespace {

TraceScopeName VolumetricFogConservativeDepthPassName("Renderer.VolumetricFogConservativeDepth");
TraceScopeName VolumetricFogMaterialSetupPassName("Renderer.VolumetricFogMaterialSetup");
TraceScopeName VolumetricFogLightScatteringPassName("Renderer.VolumetricFogLightScattering");
TraceScopeName VolumetricFogFinalIntegrationPassName("Renderer.VolumetricFogFinalIntegration");

// CS 순서와 이름이다.
enum class VolumetricFogPass : uint32 {
    ConservativeDepth,
    MaterialSetup,
    LightScattering,
    FinalIntegration
};

const shader::ShaderTypeName VolumetricFogTypes[VolumetricFogPassCount] = {
    VolumetricFogConservativeDepthComputeType, VolumetricFogMaterialSetupComputeType,
    VolumetricFogLightScatteringComputeType, VolumetricFogFinalIntegrationComputeType};

// 볼륨 형식(UE PF_FloatRGBA)과 group 크기(UE 4³ — 적분은 8×8×1)다.
constexpr graphics::PixelFormat VolumetricFogFormat = graphics::PixelFormat::RGBA16Float;
// 보수 깊이 형식이다(UE PF_R16F — GLES 3.1 image 형식에 r16f가 없어 R32Float, 40.5c절).
constexpr graphics::PixelFormat VolumetricFogConservativeDepthFormat =
    graphics::PixelFormat::R32Float;
constexpr uint32 VolumetricFogGroupSize = 4;
constexpr uint32 VolumetricFogIntegrationGroupSize = 8;
// 광원 자원 버퍼 view 이름 자리다(조명 pass와 같은 HLSL 이름).
constexpr uint32 VolumetricFogLightDataSlot = 0;
constexpr uint32 VolumetricFogLightGridSlot = 1;
// 구름 그림자 표본 값 buffer view 이름 자리다(44.5d절 VC4b4 — LightScattering).
constexpr uint32 VolumetricFogCloudShadowSamplingSlot = 2;
// 간접광 볼륨의 배치와 그 world probe의 이름 자리다(37.5p절 — LightScattering).
constexpr uint32 VolumetricFogRadiaTranslucencySlot = 3;
constexpr uint32 VolumetricFogRadiaProbeTableSlot = 4;
constexpr uint32 VolumetricFogRadiaProbeCellsSlot = 5;
// 가상 그림자의 표다(Docs/Design/VirtualShadows 8.8절 — LightScattering만).
constexpr uint32 VolumetricFogVirtualShadowPagesSlot = 6;
// 지역 안개 볼륨 buffer view 이름 자리다(MaterialSetup — 안개 pass와 같은 HLSL 이름).
constexpr uint32 VolumetricFogLocalFogVolumeDataSlot = 0;
constexpr uint32 VolumetricFogLocalFogVolumeTilesSlot = 1;
// 볼륨 라이트맵 행 buffer view 이름 자리다(30.7.3절 RS7e5a — MaterialSetup).
constexpr uint32 VolumetricFogVolumeLightmapSlot = 2;

graphics::PipelineBindingNames VolumetricFogBindingNames(VolumetricFogPass pass) noexcept {
    graphics::PipelineBindingNames names;
    switch (pass) {
    case VolumetricFogPass::ConservativeDepth:
        names.writableTextures[0] = "conservativeDepthTarget";
        break;
    case VolumetricFogPass::MaterialSetup:
        names.writableTextures[0] = "vBufferATarget";
        names.writableTextures[1] = "vBufferBTarget";
        names.bufferViews[VolumetricFogLocalFogVolumeDataSlot] = "localFogVolumeData";
        names.bufferViews[VolumetricFogLocalFogVolumeTilesSlot] = "localFogVolumeTiles";
        names.bufferViews[VolumetricFogVolumeLightmapSlot] = "volumeLightmapConstants";
        break;
    case VolumetricFogPass::LightScattering:
        names.writableTextures[0] = "lightScatteringTarget";
        names.bufferViews[VolumetricFogLightDataSlot] = "forwardLight_lightData";
        names.bufferViews[VolumetricFogLightGridSlot] = "forwardLight_lightGrid";
        names.bufferViews[VolumetricFogCloudShadowSamplingSlot] = "cloudShadowSamplingData";
        names.bufferViews[VolumetricFogRadiaTranslucencySlot] = "forwardLight_radiaTranslucency";
        names.bufferViews[VolumetricFogRadiaProbeTableSlot] = "forwardLight_radiaWorldProbeTable";
        names.bufferViews[VolumetricFogRadiaProbeCellsSlot] = "forwardLight_radiaWorldProbeCells";
        names.bufferViews[VolumetricFogVirtualShadowPagesSlot] = "forwardLight_virtualShadowPages";
        break;
    case VolumetricFogPass::FinalIntegration:
        names.writableTextures[0] = "integratedTarget";
        break;
    }

    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct VolumetricFogRecord {
    explicit VolumetricFogRecord(const SharedConstantBindings& source) noexcept : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const VolumetricFogParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    const char* what = "";
    uint32* failures = nullptr;
};

uint32 VolumetricFogGroups(int32 size, uint32 group) noexcept {
    return (static_cast<uint32>(size) + group - 1) / group;
}

Result<GraphTexture> CreateVolumetricFogVolume(RenderGraph& graph, const IntVec3& grid,
                                               const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(grid.x);
    desc.height = static_cast<uint32>(grid.y);
    desc.depth = static_cast<uint32>(grid.z);
    desc.format = VolumetricFogFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

Result<GraphTexture> CreateVolumetricFogConservativeDepth(RenderGraph& graph,
                                                          const IntVec3& grid) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(grid.x);
    desc.height = static_cast<uint32>(grid.y);
    desc.format = VolumetricFogConservativeDepthFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, "VolumetricFogConservativeDepth");
}

Result<GraphTextureView> VolumetricFogWriteView(RenderGraph& graph, GraphTexture texture) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, desc);
}

} // namespace

Result<void> OpenVolumetricFog(Allocator& allocator, ShaderSet& shaders,
                               const SharedConstantSlotTable& slots,
                               VolumetricFogShaders& out) noexcept {
    VolumetricFogShaders opened;
    const char* reason = nullptr;
    for (uint32 index = 0; index < VolumetricFogPassCount; ++index) {
        auto entry = shaders.FindEntry(VolumetricFogTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer volumetric fog {Type} shared constant map failed: {Reason}",
                       VolumetricFogTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<VolumetricFogParameters>(), stages,
            VolumetricFogBindingNames(static_cast<VolumetricFogPass>(index)), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer volumetric fog {Type} resource map failed: {Reason}",
                       VolumetricFogTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        opened.entries[index] = entry.Value();
        opened.slotMaps[index] = slotMap.Value();
        opened.resourceMaps[index] = Move(map.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

namespace {

// CS 하나를 넣는다. parameters의 쓰기·읽기 칸은 호출자가 채웠다.
Result<void> AddVolumetricFogPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VolumetricFogShaders& opened, VolumetricFogPass pass,
                                  const SharedConstantBindings& bindings,
                                  VolumetricFogParameters* parameters, ComputeGroupCount groups,
                                  TraceScopeName& name, const char* what) noexcept {
    const uint32 index = static_cast<uint32>(pass);
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = VolumetricFogBindingNames(pass);
    auto pipeline = cache.FindOrCreate(request);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer volumetric fog {Pass} pipeline could not be created: {Error}", what,
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    GraphPassAccesses accesses(graph);
    if (auto collected =
            CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                     shader::ShaderParameterLayoutOf<VolumetricFogParameters>(),
                                     parameters, opened.resourceMaps[index].Get());
        !collected) {
        return collected;
    }

    VolumetricFogRecord record(bindings);
    record.slotMap = opened.slotMaps[index];
    record.resourceMap = opened.resourceMaps[index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups = groups;
    record.what = what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(record.pipeline);
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !context.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer volumetric fog {Pass} could not bind its constants or "
                               "resources; the pass does nothing",
                               record.what);
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 광원 자원을 파라미터에 넣는다(LightScattering만 읽는다 — 다른 CS의 지도에는 없어 모이지 않는다).
void FillVolumetricFogLighting(const DeferredLightingInputs& lighting,
                               VolumetricFogParameters& parameters) noexcept {
    parameters.forwardLight.lightData.view = lighting.lightData;
    parameters.forwardLight.lightGrid.view = lighting.lightGrid;
    parameters.forwardLight.shadowAtlas.texture = lighting.shadowAtlas;
    parameters.forwardLight.virtualShadowPages.view = lighting.virtualShadows.pages;
    parameters.forwardLight.virtualShadowPool.texture = lighting.virtualShadows.pool;
    parameters.forwardLight.skyLightCube.texture = lighting.skyLightCube;
    parameters.forwardLight.skyIrradiance.texture = lighting.skyIrradiance;
    parameters.forwardLight.preintegratedGf.texture = lighting.preintegratedGf;
    parameters.forwardLight.reflectionCubeArray.texture = lighting.reflectionCubeArray;
    parameters.forwardLight.indirectOcclusion.texture = lighting.screenAmbientOcclusion;
    parameters.forwardLight.indirectIrradiance.texture = lighting.screenIndirectIrradiance;
    parameters.forwardLight.indirectIrradiance.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    parameters.forwardLight.radiaTranslucency.view = lighting.radiaTranslucency;
    parameters.forwardLight.radiaWorldProbeTable.view = lighting.radiaWorldProbeTable;
    parameters.forwardLight.radiaWorldProbeCells.view = lighting.radiaWorldProbeCells;
    parameters.forwardLight.subsurfaceProfileAtlas.texture = lighting.subsurfaceProfileAtlas;
    parameters.forwardLight.lightProfileAtlas.texture = lighting.lightProfileAtlas;
    parameters.forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters.forwardLight.rectLightAtlas.texture = lighting.rectLightAtlas;
    parameters.forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
    parameters.forwardLight.skyLightCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters.forwardLight.reflectionCubeArray.sampler =
        SamplerOverride::Of(SkyLightCubeSampler());
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b4)이다.
    parameters.cloudShadowMaps.map0.texture = lighting.cloudShadowMaps[0];
    parameters.cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters.cloudShadowMaps.map1.texture = lighting.cloudShadowMaps[1];
    parameters.cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
}

} // namespace

Result<VolumetricFogOutputs> AddVolumetricFogPasses(RenderGraph& graph, PipelineCache& cache,
                                                    ShaderSet& shaders,
                                                    const VolumetricFogShaders& opened,
                                                    const VolumetricFogInputs& inputs) noexcept {
    using ResultType = Result<VolumetricFogOutputs>;
    if (!opened.IsOpen() || inputs.lighting == nullptr || inputs.bindings == nullptr ||
        inputs.sceneDepth.IsNull() || inputs.grid.x <= 0 || inputs.grid.y <= 0 ||
        inputs.grid.z <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.distantSkyLightLut.IsNull()) {
        Log::Error(LogRenderer, "Renderer volumetric fog needs the distant sky light LUT (or the "
                                "black LUT without an atmosphere); it adds no volumetric fog");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 구름 그림자 맵은 LightScattering이 읽는다(44.5d절 VC4b4 — 없는 광원도 검정 1×1).
    if (inputs.lighting->cloudShadowMaps[0].IsNull() ||
        inputs.lighting->cloudShadowMaps[1].IsNull() || inputs.cloudShadowSampling.IsNull()) {
        Log::Error(LogRenderer, "Renderer volumetric fog needs both cloud shadow maps (black when "
                                "absent) and the cloud shadow sampling buffer; it adds no "
                                "volumetric fog");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.lighting->radiaTranslucency.IsNull() ||
        inputs.lighting->radiaWorldProbeTable.IsNull() ||
        inputs.lighting->radiaWorldProbeCells.IsNull()) {
        Log::Error(LogRenderer, "Renderer volumetric fog needs the layout of the indirect lighting "
                                "volume (empty when there is none); it adds no volumetric fog");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.localFogVolumeData.IsNull() || inputs.localFogVolumeTiles.IsNull()) {
        Log::Error(LogRenderer, "Renderer volumetric fog needs the local fog volume data and tiles "
                                "(a header with no volumes when there are none); it adds no "
                                "volumetric fog");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.volumeLightmapConstants.IsNull() || inputs.volumeLightmapStack.IsNull() ||
        inputs.volumeLightmapAmbient.IsNull()) {
        Log::Error(LogRenderer,
                   "Renderer volumetric fog needs the volume lightmap row and textures "
                   "(zeros and empty volumes when there is none); it adds no "
                   "volumetric fog");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto vBufferA = CreateVolumetricFogVolume(graph, inputs.grid, "VolumetricFogVBufferA");
    auto vBufferB = CreateVolumetricFogVolume(graph, inputs.grid, "VolumetricFogVBufferB");
    auto scattering = CreateVolumetricFogVolume(graph, inputs.grid, "VolumetricFogLightScattering");
    auto integrated = CreateVolumetricFogVolume(graph, inputs.grid, "VolumetricFogIntegrated");
    if (!vBufferA || !vBufferB || !scattering || !integrated) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    auto writeA = VolumetricFogWriteView(graph, vBufferA.Value());
    auto writeB = VolumetricFogWriteView(graph, vBufferB.Value());
    auto writeScattering = VolumetricFogWriteView(graph, scattering.Value());
    auto writeIntegrated = VolumetricFogWriteView(graph, integrated.Value());
    VolumetricFogParameters* setup = graph.AllocateParameters<VolumetricFogParameters>();
    VolumetricFogParameters* light = graph.AllocateParameters<VolumetricFogParameters>();
    VolumetricFogParameters* integrate = graph.AllocateParameters<VolumetricFogParameters>();
    if (!writeA || !writeB || !writeScattering || !writeIntegrated || setup == nullptr ||
        light == nullptr || integrate == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    VolumetricFogOutputs outputs;
    outputs.integrated = integrated.Value();
    outputs.lightScattering = scattering.Value();
    // 보수 깊이(40.5c절 — 셀 화면 사각형의 가장 먼 장치 깊이)다.
    if (inputs.conservativeDepth) {
        auto depth = CreateVolumetricFogConservativeDepth(graph, inputs.grid);
        if (!depth) {
            return ResultType::Failure(depth.Error());
        }

        auto writeDepth = VolumetricFogWriteView(graph, depth.Value());
        VolumetricFogParameters* conservative = graph.AllocateParameters<VolumetricFogParameters>();
        if (!writeDepth || conservative == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        conservative->conservativeDepthTarget.view = writeDepth.Value();
        conservative->sceneDepth.texture = inputs.sceneDepth;
        // 셀 하나를 그룹 하나가 맡는다(43.5a절 BW1 — 셰이더 groupshared 축약).
        const ComputeGroupCount depthGroups{static_cast<uint32>(inputs.grid.x),
                                            static_cast<uint32>(inputs.grid.y), 1};
        if (auto added = AddVolumetricFogPass(
                graph, cache, shaders, opened, VolumetricFogPass::ConservativeDepth,
                *inputs.bindings, conservative, depthGroups, VolumetricFogConservativeDepthPassName,
                "conservative depth");
            !added) {
            return ResultType::Failure(added.Error());
        }

        outputs.conservativeDepth = depth.Value();
    }

    const ComputeGroupCount cellGroups{VolumetricFogGroups(inputs.grid.x, VolumetricFogGroupSize),
                                       VolumetricFogGroups(inputs.grid.y, VolumetricFogGroupSize),
                                       VolumetricFogGroups(inputs.grid.z, VolumetricFogGroupSize)};
    setup->vBufferATarget.view = writeA.Value();
    setup->vBufferBTarget.view = writeB.Value();
    setup->sceneDepth.texture = inputs.sceneDepth;
    setup->localFogVolumeData.view = inputs.localFogVolumeData;
    setup->localFogVolumeTiles.view = inputs.localFogVolumeTiles;
    // 볼륨 머티리얼 voxel화 atlas(40.5i절 VF5)다. 없으면 1×1 검정이다(셰이더가 크기로 건너뛴다).
    GraphTexture voxelScattering = inputs.voxels.scattering;
    GraphTexture voxelEmissive = inputs.voxels.emissive;
    if (voxelScattering.IsNull() || voxelEmissive.IsNull()) {
        auto black = CreateSkyAtmosphereBlackLut(graph, "VolumetricFogNoVoxels");
        if (!black) {
            return ResultType::Failure(black.Error());
        }

        voxelScattering = black.Value();
        voxelEmissive = black.Value();
    }

    setup->voxelScattering.texture = voxelScattering;
    setup->voxelEmissive.texture = voxelEmissive;
    setup->volumeLightmapConstants.view = inputs.volumeLightmapConstants;
    setup->volumeLightmapStack.texture = inputs.volumeLightmapStack;
    setup->volumeLightmapStack.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    setup->volumeLightmapAmbient.texture = inputs.volumeLightmapAmbient;
    setup->volumeLightmapAmbient.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    if (auto added = AddVolumetricFogPass(
            graph, cache, shaders, opened, VolumetricFogPass::MaterialSetup, *inputs.bindings,
            setup, cellGroups, VolumetricFogMaterialSetupPassName, "material setup");
        !added) {
        return ResultType::Failure(added.Error());
    }

    light->vBufferA.texture = vBufferA.Value();
    light->vBufferB.texture = vBufferB.Value();
    light->lightScatteringTarget.view = writeScattering.Value();
    light->sceneDepth.texture = inputs.sceneDepth;
    // 없는 history·보수 깊이 자리에는 이미 묶인 텍스처를 둔다(셰이더는 가중치 0·표지 끔이라 읽지
    // 않는다 — 그래프에 새 자원을 만들지 않는다).
    light->conservativeDepth.texture =
        outputs.conservativeDepth.IsNull() ? inputs.sceneDepth : outputs.conservativeDepth;
    light->prevConservativeDepth.texture = inputs.prevConservativeDepth.IsNull()
                                               ? light->conservativeDepth.texture
                                               : inputs.prevConservativeDepth;
    light->lightScatteringHistory.texture =
        inputs.lightScatteringHistory.IsNull() ? vBufferA.Value() : inputs.lightScatteringHistory;
    light->skyDistantLightLut.texture = inputs.distantSkyLightLut;
    FillVolumetricFogLighting(*inputs.lighting, *light);
    light->cloudShadowSamplingData.view = inputs.cloudShadowSampling;
    if (auto added = AddVolumetricFogPass(
            graph, cache, shaders, opened, VolumetricFogPass::LightScattering, *inputs.bindings,
            light, cellGroups, VolumetricFogLightScatteringPassName, "light scattering");
        !added) {
        return ResultType::Failure(added.Error());
    }

    integrate->lightScattering.texture = scattering.Value();
    integrate->integratedTarget.view = writeIntegrated.Value();
    const ComputeGroupCount columnGroups{
        VolumetricFogGroups(inputs.grid.x, VolumetricFogIntegrationGroupSize),
        VolumetricFogGroups(inputs.grid.y, VolumetricFogIntegrationGroupSize), 1};
    if (auto added = AddVolumetricFogPass(
            graph, cache, shaders, opened, VolumetricFogPass::FinalIntegration, *inputs.bindings,
            integrate, columnGroups, VolumetricFogFinalIntegrationPassName, "final integration");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(outputs);
}

} // namespace rocks::render
