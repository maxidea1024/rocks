#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RendererHeterogeneousVolumeShared.h"
#include "RendererMaterialDraw.h"

// voxel 격자 그림자 pipeline의 GPU pass다(Docs/Design/Renderer 47.5f절 HV7b1·HV7b2 — UE
// BuildOrthoVoxelGrid·BuildMajorantVoxelGrid·RenderVolumetricShadowMapForLightWithVoxelGridCS·
// RenderAdaptiveVolumetricCameraMapWithVoxelGrid·RenderTransmittanceWithVoxelGridCS). 장면 렌더마다
// 격자 하나를 만든다: 만들기 테이블(view·볼륨 값)을 올리고 voxel 크기 → 할당 → raster tile → 간접
// 인자 엔진 CS 뒤 볼륨마다 머티리얼 래스터 CS를 간접 dispatch하고 majorant 격자를 만든다. 격자
// 광원·카메라 맵은 격자 그림자 CS 하나가 list를 만들고 HV6b 압축 CS가 view AVSM 버퍼에
// 쓴다(RendererHeterogeneousVolume.cpp). 디버그 보기는 격자 투과율을 휘도 타깃에 쓴다.
namespace rocks::render {

namespace {

TraceScopeName HeterogeneousVolumeGridClearPassName("Renderer.HeterogeneousVolumeGridClear");
TraceScopeName
    HeterogeneousVolumeGridVoxelSizePassName("Renderer.HeterogeneousVolumeGridVoxelSize");
TraceScopeName HeterogeneousVolumeGridAllocatePassName("Renderer.HeterogeneousVolumeGridAllocate");
TraceScopeName
    HeterogeneousVolumeGridRasterTilesPassName("Renderer.HeterogeneousVolumeGridRasterTiles");
TraceScopeName
    HeterogeneousVolumeGridIndirectArgsPassName("Renderer.HeterogeneousVolumeGridIndirectArgs");
TraceScopeName
    HeterogeneousVolumeGridRasterizePassName("Renderer.HeterogeneousVolumeGridRasterize");
TraceScopeName
    HeterogeneousVolumeGridShadowMapPassName("Renderer.HeterogeneousVolumeGridShadowMap");
TraceScopeName HeterogeneousVolumeGridMajorantPassName("Renderer.HeterogeneousVolumeGridMajorant");
TraceScopeName HeterogeneousVolumeGridMajorantDownsamplePassName(
    "Renderer.HeterogeneousVolumeGridMajorantDownsample");
TraceScopeName
    HeterogeneousVolumeGridMajorantCopyPassName("Renderer.HeterogeneousVolumeGridMajorantCopy");
TraceScopeName HeterogeneousVolumeGridDebugPassName("Renderer.HeterogeneousVolumeGridDebug");

// 래스터 CS의 쓰기 버퍼 수다(HeterogeneousVolumeVoxelGridBindingNames 순서).
constexpr uint32 HeterogeneousVolumeGridWriteCount = 8;
// 간접 인자 원소 수다(묶음 x·y·z).
constexpr uint64 HeterogeneousVolumeGridIndirectArgumentCount = 3;

// 만들기 엔진 CS의 이름 표다(버퍼 view slot 0 테이블, 쓰기 버퍼 slot 0–5 top·indirection·
// indirection 할당자·raster tile·tile 할당자·간접 인자).
graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridBuildBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeGridTableName;
    names.writableBuffers[0] = HeterogeneousVolumeGridTopName;
    names.writableBuffers[1] = HeterogeneousVolumeGridIndirectionName;
    names.writableBuffers[2] = HeterogeneousVolumeGridIndirectionAllocatorName;
    names.writableBuffers[3] = HeterogeneousVolumeGridRasterTilesName;
    names.writableBuffers[4] = HeterogeneousVolumeGridRasterTileAllocatorName;
    names.writableBuffers[5] = HeterogeneousVolumeGridIndirectArgsName;
    return names;
}

// 격자 그림자 CS의 이름 표다(버퍼 view slot 0 광원 데이터, 1–3 top·indirection·소멸, 쓰기 버퍼
// slot 0 list).
graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridShadowBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeGridShadowDataName;
    names.bufferViews[1] = HeterogeneousVolumeGridTopInputName;
    names.bufferViews[2] = HeterogeneousVolumeGridIndirectionInputName;
    names.bufferViews[3] = HeterogeneousVolumeGridExtinctionInputName;
    names.writableBuffers[0] = HeterogeneousVolumeGridShadowListName;
    return names;
}

// majorant CS의 이름 표다(47.5f절 HV7b2 — 버퍼 view slot 0–3 top·indirection·소멸·입력, 쓰기 버퍼
// slot 0 출력).
graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridMajorantBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeMajorantTopName;
    names.bufferViews[1] = HeterogeneousVolumeMajorantIndirectionName;
    names.bufferViews[2] = HeterogeneousVolumeMajorantExtinctionName;
    names.bufferViews[3] = HeterogeneousVolumeMajorantInputName;
    names.writableBuffers[0] = HeterogeneousVolumeMajorantOutputName;
    return names;
}

// 디버그 보기 CS의 이름 표다(47.5f절 HV7b2 — 버퍼 view slot 0–5 top·indirection·소멸·발광·산란·
// majorant, 쓰기 텍스처 slot 0 휘도 타깃).
graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridDebugBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeGridDebugTopName;
    names.bufferViews[1] = HeterogeneousVolumeGridDebugIndirectionName;
    names.bufferViews[2] = HeterogeneousVolumeGridDebugExtinctionName;
    names.bufferViews[3] = HeterogeneousVolumeGridDebugEmissionName;
    names.bufferViews[4] = HeterogeneousVolumeGridDebugScatteringName;
    names.bufferViews[5] = HeterogeneousVolumeGridDebugMajorantName;
    names.writableTextures[0] = HeterogeneousVolumeGridDebugOutputName;
    return names;
}

// 디버그 보기 CS 한 번의 기록이다(View 상수 — 그래프 arena).
struct HeterogeneousVolumeGridDebugRecord {
    explicit HeterogeneousVolumeGridDebugRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const HeterogeneousVolumeVoxelGridDebugParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    HeterogeneousVolumeVoxelGridDebugConstants constants{};
    uint32 groupsX = 1;
    uint32 groupsY = 1;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolumeGridDebug(
    GraphPassContext& pass, const HeterogeneousVolumeGridDebugRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const bool constants =
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters).IsOk() &&
                       constants;
    if (!bound) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 지운 타깃이 남는다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume voxel grid debug view could not bind its "
                       "constants or resources; the debug view is empty this frame");
        }

        return;
    }

    commands.Dispatch(record.groupsX, record.groupsY, 1);
}

// 엔진 CS 한 번의 기록이다(만들기 넷·격자 그림자 — 파라미터·root 상수 형식마다).
template <typename Parameters, typename Constants>
struct HeterogeneousVolumeGridDispatchRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    Constants constants{};
    uint32 groupsX = 1;
    uint32 groupsY = 1;
    uint32 groupsZ = 1;
    const char* label = nullptr;
    uint32* failures = nullptr;
};

// 엔진 CS 하나를 (x, y, z) 묶음으로 넣는다(label은 알림 이름). 파이프라인을 만들지 못하면 Log
// Error와 그 오류다.
template <typename Parameters, typename Constants>
Result<void> AddHeterogeneousVolumeGridDispatch(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
    const ShaderResourceMap& resourceMap, const graphics::PipelineBindingNames& names,
    const Parameters* parameters, const Constants& constants, uint32 groupsX, uint32 groupsY,
    uint32 groupsZ, TraceScopeName& name, const char* label) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes = sizeof(Constants);
    request.state.bindings = names;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume voxel grid {Pass} pipeline could not be created: "
                   "{Error}",
                   label, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap);
        !collected) {
        return collected;
    }

    HeterogeneousVolumeGridDispatchRecord<Parameters, Constants> record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    record.groupsX = groupsX;
    record.groupsY = groupsY;
    record.groupsZ = groupsZ;
    record.label = label;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer heterogeneous volume voxel grid {Pass} pass could not "
                               "bind its resources; the voxel grid shadows are undefined this "
                               "frame",
                               record.label);
                }

                return;
            }

            commands.Dispatch(record.groupsX, record.groupsY, record.groupsZ);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// R32Uint 쓰기 view를 value로 지우는 pass다(what은 알림 이름 — 실패하면 그래프마다 Error 한 번).
Result<void> AddHeterogeneousVolumeGridClear(RenderGraph& graph, GraphBufferView target,
                                             uint32 value, const char* what) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    uint32* failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        HeterogeneousVolumeGridClearPassName, GraphPassKind::Compute, GraphPassFlags::None,
        accesses, [target, value, what, failed](GraphPassContext& pass) noexcept {
            auto cleared = pass.Commands().ClearWritableBufferView(pass.View(target), value);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer heterogeneous volume voxel grid {What} could not be cleared "
                           "({Error}); the voxel grid shadows are undefined this frame",
                           what, ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 볼륨 하나의 래스터 간접 dispatch다(그래프 arena).
struct HeterogeneousVolumeGridRasterizeRecord {
    explicit HeterogeneousVolumeGridRasterizeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    HeterogeneousVolumeConstants constants{};
    GraphBufferView writes[HeterogeneousVolumeGridWriteCount];
    GraphBuffer arguments;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolumeGridRasterize(
    GraphPassContext& pass, const HeterogeneousVolumeGridRasterizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    const MeshDrawConstants draw{};
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&record.constants),
                                  sizeof(record.constants));
    // 실패한 첫 묶기를 남긴다(원인을 모르면 고칠 수 없다).
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, material.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*material.resourceMap, record.parameters)) {
        failed = "scene resources";
    } else if (!BindMaterial(pass, material)) {
        failed = "material constants or textures";
    } else if (!commands.SetDrawConstants(graphics::DrawConstantBytes(draw))) {
        failed = "draw constants";
    } else {
        for (const ShaderConstantPlacement& placement : record.constantMap->Placements()) {
            if (!commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot,
                                          bytes)) {
                failed = "volume constants";
                break;
            }
        }
    }

    if (failed != nullptr) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 그 볼륨은 격자에 없다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume voxel grid rasterization could not bind its "
                       "{What}; the volume is left out of the voxel grid this frame",
                       failed);
        }

        return;
    }

    for (uint32 slot = 0; slot < HeterogeneousVolumeGridWriteCount; ++slot) {
        commands.SetWritableBufferView(slot, pass.View(record.writes[slot]));
    }

    commands.DispatchIndirect(pass.Buffer(record.arguments), 0);
}

// 축 하나의 만들기 묶음 수다(올림 — 4³ 묶음).
uint32 HeterogeneousVolumeGridGroups(int32 size) noexcept {
    return (static_cast<uint32>(size) + HeterogeneousVolumeVoxelGridGroupSize - 1) /
           HeterogeneousVolumeVoxelGridGroupSize;
}

shader::ShaderFloat4 HeterogeneousVolumeGridFloat4(const Vec3d& value, float w) noexcept {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z),
            w};
}

} // namespace

graphics::PipelineBindingNames HeterogeneousVolumeVoxelGridBindingNames() noexcept {
    graphics::PipelineBindingNames names = HeterogeneousVolumeBindingNames();
    for (StringView& name : names.writableTextures) {
        name = {};
    }

    names.writableBuffers[0] = HeterogeneousVolumeGridTopOutputName;
    names.writableBuffers[1] = HeterogeneousVolumeGridIndirectionOutputName;
    names.writableBuffers[2] = HeterogeneousVolumeGridBottomAllocatorOutputName;
    names.writableBuffers[3] = HeterogeneousVolumeGridExtinctionOutputName;
    names.writableBuffers[4] = HeterogeneousVolumeGridEmissionOutputName;
    names.writableBuffers[5] = HeterogeneousVolumeGridScatteringOutputName;
    names.writableBuffers[6] = HeterogeneousVolumeGridRasterTilesOutputName;
    names.writableBuffers[7] = HeterogeneousVolumeGridRasterTileAllocatorOutputName;
    return names;
}

Result<void> OpenHeterogeneousVolumeVoxelGrid(Allocator& allocator, ShaderSet& shaders,
                                              const SharedConstantSlotTable& slots,
                                              HeterogeneousVolumeVoxelGridShaders& out) noexcept {
    const shader::ShaderTypeName* const
        buildTypes[HeterogeneousVolumeVoxelGridShaders::BuildCount] = {
            &HeterogeneousVolumeVoxelGridVoxelSizeComputeType,
            &HeterogeneousVolumeVoxelGridAllocateComputeType,
            &HeterogeneousVolumeVoxelGridRasterTilesComputeType,
            &HeterogeneousVolumeVoxelGridIndirectArgsComputeType};
    HeterogeneousVolumeVoxelGridShaders opened;
    const auto build = [&](const shader::ShaderTypeName& type,
                           const shader::ShaderParameterLayout& layout,
                           const graphics::PipelineBindingNames& names, uint32& entry,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        auto found = shaders.FindEntry(type.hash, shader::NoVertexInputType);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(found.Value())};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
        if (!built) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume {Type} resource map failed: {Reason}",
                       type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        map = Move(owned.Value());
        entry = found.Value();
        return Result<void>::Success();
    };
    for (uint32 index = 0; index < HeterogeneousVolumeVoxelGridShaders::BuildCount; ++index) {
        if (auto built =
                build(*buildTypes[index],
                      shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridParameters>(),
                      HeterogeneousVolumeVoxelGridBuildBindingNames(), opened.buildEntries[index],
                      opened.buildMaps[index]);
            !built) {
            return built;
        }
    }

    if (auto built = build(
            HeterogeneousVolumeVoxelGridShadowMapComputeType,
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridShadowParameters>(),
            HeterogeneousVolumeVoxelGridShadowBindingNames(), opened.shadowEntry, opened.shadowMap);
        !built) {
        return built;
    }

    // majorant 셋과 디버그 보기(47.5f절 HV7b2)다.
    const shader::ShaderTypeName* const
        majorantTypes[HeterogeneousVolumeVoxelGridShaders::MajorantCount] = {
            &HeterogeneousVolumeVoxelGridMajorantComputeType,
            &HeterogeneousVolumeVoxelGridMajorantDownsampleComputeType,
            &HeterogeneousVolumeVoxelGridMajorantCopyComputeType};
    for (uint32 index = 0; index < HeterogeneousVolumeVoxelGridShaders::MajorantCount; ++index) {
        if (auto built = build(
                *majorantTypes[index],
                shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridMajorantParameters>(),
                HeterogeneousVolumeVoxelGridMajorantBindingNames(), opened.majorantEntries[index],
                opened.majorantMaps[index]);
            !built) {
            return built;
        }
    }

    if (auto built = build(
            HeterogeneousVolumeVoxelGridDebugComputeType,
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridDebugParameters>(),
            HeterogeneousVolumeVoxelGridDebugBindingNames(), opened.debugEntry, opened.debugMap);
        !built) {
        return built;
    }

    const shader::ShaderBindingLayout* debugStages[] = {shaders.BindingLayout(opened.debugEntry)};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, debugStages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume voxel grid debug shared constant map failed: "
                   "{Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    opened.debugSlotMap = slotMap.Value();
    out = Move(opened);
    return Result<void>::Success();
}

Result<void> RendererGpu::AddHeterogeneousVolumeVoxelGridPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures, const RenderViewResult& view,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    GraphTexture blueNoise, const HeterogeneousVolumeVoxelGrid& grid, uint32 jitterFrame,
    HeterogeneousVolumeVoxelGridResources& out) noexcept {
    out = HeterogeneousVolumeVoxelGridResources{};
    out.built = true;
    if (grid.IsEmpty() || grid.views.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!heterogeneousVolumeVoxelGrid_.IsOpen()) {
        if (!heterogeneousVolumeVoxelGridMissingReported_) {
            heterogeneousVolumeVoxelGridMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volume voxel grids need the voxel grid compute "
                         "shaders (recook the engine shaders); heterogeneous volumes cast no "
                         "voxel grid shadows and are missing from path traced views (reported "
                         "once)");
        }

        return Result<void>::Success();
    }

    // 장치 typed buffer 상한(47.5f절): top·indirection·raster tile이 넘으면 빈 격자(바뀔 때
    // Warning), bottom은 voxel 수를 줄인다(Warning 한 번 — 넘침 규칙으로 맞는다). bottom 번호는 29
    // bit다.
    const auto limits = device.Caps().limits;
    const uint64 elementLimit = limits.texelBufferElements;
    const uint64 cells = grid.TopCellCount();
    const uint64 indirectionCells = grid.IndirectionCellCount();
    const uint64 tileElements = 2ull * grid.MaxRasterTiles();
    if (cells > elementLimit || indirectionCells > elementLimit || tileElements > elementLimit) {
        if (cells != lastHeterogeneousVolumeVoxelGridTooLarge_) {
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volume voxel grid of {Cells} top cells needs "
                         "buffers larger than the device typed buffer of {Limit} elements; the "
                         "grid is left empty (raise the minimum voxel sizes)",
                         cells, elementLimit);
        }

        lastHeterogeneousVolumeVoxelGridTooLarge_ = cells;
        return Result<void>::Success();
    }

    lastHeterogeneousVolumeVoxelGridTooLarge_ = 0;
    const uint64 indexLimit = HeterogeneousVolumeVoxelGridEmptyIndex;
    const uint64 maxVoxels = elementLimit / 2u < indexLimit ? elementLimit / 2u : indexLimit;
    uint64 voxels = grid.options.bottomVoxelCount > 0 ? grid.options.bottomVoxelCount : 1u;
    if (voxels > maxVoxels) {
        if (!heterogeneousVolumeVoxelGridBottomClampReported_) {
            heterogeneousVolumeVoxelGridBottomClampReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volume voxel grid bottom level of {Voxels} voxels "
                         "exceeds the device typed buffer of {Limit} elements or the voxel index "
                         "range; it is reduced to {Reduced} voxels and cells that do not fit stay "
                         "empty (reported once)",
                         voxels, elementLimit, maxVoxels);
        }

        voxels = maxVoxels;
    }

    // 만들기 테이블(47.5f절 결정): view마다 float4 일곱, 볼륨마다 float4 둘(격자 공간).
    const uint32 viewCount = static_cast<uint32>(grid.views.Size());
    const uint32 volumeCount = static_cast<uint32>(grid.volumes.Size());
    Array<shader::ShaderFloat4> table(*allocator_);
    if (auto sized = table.TryResize(
            static_cast<usize>(viewCount) * HeterogeneousVolumeVoxelGridViewFloat4Count +
            static_cast<usize>(volumeCount) * HeterogeneousVolumeVoxelGridVolumeFloat4Count);
        !sized) {
        return sized;
    }

    usize at = 0;
    for (const HeterogeneousVolumeGridReferenceView& gridView : grid.views) {
        for (const Vector4<double>& plane : gridView.planes) {
            table[at++] = HeterogeneousVolumeGridFloat4(Vec3d(plane.x, plane.y, plane.z),
                                                        static_cast<float>(plane.w));
        }

        table[at++] = HeterogeneousVolumeGridFloat4(gridView.cameraPosition,
                                                    static_cast<float>(gridView.pixelWidth));
        table[at++] = HeterogeneousVolumeGridFloat4(gridView.forward, 0.0f);
    }

    for (const HeterogeneousVolumeViewItem& item : grid.volumes) {
        const HeterogeneousVolumeBounds& bounds = item.worldBounds;
        table[at++] = HeterogeneousVolumeGridFloat4(bounds.origin - bounds.extent - grid.origin,
                                                    item.desc.minimumVoxelSize);
        table[at++] =
            HeterogeneousVolumeGridFloat4(bounds.origin + bounds.extent - grid.origin, 0.0f);
    }

    auto tableView =
        UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(table.Data(), table.Size()),
                           "HeterogeneousVolumeGridTable");
    if (!tableView) {
        return Result<void>::Failure(tableView.Error());
    }

    // buffer(47.5f절 — R32Uint): top·indirection은 빈 값, 할당자는 0으로 지운다. raster
    // tile·bottom은 할당한 자리만 읽는다.
    HeterogeneousVolumeUintBuffer top;
    HeterogeneousVolumeUintBuffer indirection;
    HeterogeneousVolumeUintBuffer indirectionAllocator;
    HeterogeneousVolumeUintBuffer tiles;
    HeterogeneousVolumeUintBuffer tileAllocator;
    HeterogeneousVolumeUintBuffer bottomAllocator;
    HeterogeneousVolumeUintBuffer extinction;
    HeterogeneousVolumeUintBuffer emission;
    HeterogeneousVolumeUintBuffer scattering;
    struct BufferRequest {
        uint64 count;
        const char* name;
        HeterogeneousVolumeUintBuffer* out;
    };
    const BufferRequest requests[] = {
        {cells, "HeterogeneousVolumeGridTop", &top},
        {indirectionCells, "HeterogeneousVolumeGridIndirection", &indirection},
        {2u, "HeterogeneousVolumeGridIndirectionAllocator", &indirectionAllocator},
        {tileElements, "HeterogeneousVolumeGridRasterTiles", &tiles},
        {1u, "HeterogeneousVolumeGridRasterTileAllocator", &tileAllocator},
        {2u, "HeterogeneousVolumeGridBottomAllocator", &bottomAllocator},
        {2u * voxels, "HeterogeneousVolumeGridExtinction", &extinction},
        {2u * voxels, "HeterogeneousVolumeGridEmission", &emission},
        {2u * voxels, "HeterogeneousVolumeGridScattering", &scattering}};
    for (const BufferRequest& request : requests) {
        auto created = CreateHeterogeneousVolumeUintBuffer(graph, request.count, request.name);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        *request.out = created.Value();
    }

    // 간접 인자(Indirect 사용 — 간접 인자 CS가 쓴다)다.
    graphics::BufferDesc argumentsDesc;
    argumentsDesc.size = HeterogeneousVolumeGridIndirectArgumentCount * sizeof(uint32);
    argumentsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                          graphics::BufferUsage::Indirect;
    auto arguments = graph.CreateBuffer(argumentsDesc, "HeterogeneousVolumeGridIndirectArgs");
    if (!arguments) {
        return Result<void>::Failure(arguments.Error());
    }

    graphics::BufferViewDesc argumentsViewDesc;
    argumentsViewDesc.format = graphics::PixelFormat::R32Uint;
    argumentsViewDesc.access = graphics::ViewAccess::ReadWrite;
    auto argumentsWrite = graph.CreateBufferView(arguments.Value(), argumentsViewDesc);
    if (!argumentsWrite) {
        return Result<void>::Failure(argumentsWrite.Error());
    }

    struct ClearRequest {
        GraphBufferView target;
        uint32 value;
        const char* what;
    };
    const ClearRequest clears[] = {
        {top.write, HeterogeneousVolumeVoxelGridClearValue, "top level"},
        {indirection.write, HeterogeneousVolumeVoxelGridClearValue, "indirection level"},
        {indirectionAllocator.write, 0u, "indirection allocator"},
        {tileAllocator.write, 0u, "raster tile allocator"},
        {bottomAllocator.write, 0u, "bottom level allocator"}};
    for (const ClearRequest& clear : clears) {
        if (auto cleared =
                AddHeterogeneousVolumeGridClear(graph, clear.target, clear.value, clear.what);
            !cleared) {
            return cleared;
        }
    }

    // 만들기 CS 넷(47.5f절 1–4단계)이다.
    auto* buildParameters = graph.AllocateParameters<HeterogeneousVolumeVoxelGridParameters>();
    if (buildParameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    buildParameters->heterogeneousVolumeGridTable.view = tableView.Value();
    buildParameters->heterogeneousVolumeGridTop.view = top.write;
    buildParameters->heterogeneousVolumeGridIndirection.view = indirection.write;
    buildParameters->heterogeneousVolumeGridIndirectionAllocator.view = indirectionAllocator.write;
    buildParameters->heterogeneousVolumeGridRasterTiles.view = tiles.write;
    buildParameters->heterogeneousVolumeGridRasterTileAllocator.view = tileAllocator.write;
    buildParameters->heterogeneousVolumeGridIndirectArgs.view = argumentsWrite.Value();
    const HeterogeneousVolumeVoxelGridOptions& options = grid.options;
    const Vec3d gridSize = grid.boundsMax - grid.boundsMin;
    HeterogeneousVolumeVoxelGridConstants constants{};
    constants.gridMin = HeterogeneousVolumeGridFloat4(grid.boundsMin - grid.origin, 0.0f);
    constants.gridSize = HeterogeneousVolumeGridFloat4(gridSize, 0.0f);
    constants.gridTop = {static_cast<uint32>(grid.topResolution.x),
                         static_cast<uint32>(grid.topResolution.y),
                         static_cast<uint32>(grid.topResolution.z), static_cast<uint32>(cells)};
    constants.gridCounts = {viewCount, volumeCount,
                            static_cast<uint32>(options.bottomLevelResolution),
                            options.indirection ? 1u : 0u};
    constants.gridRates = {options.shadingRateInFrustum, options.shadingRateOutOfFrustum,
                           options.minVoxelSizeInFrustum, options.minVoxelSizeOutsideFrustum};
    constants.gridLimits = {static_cast<uint32>(indirectionCells),
                            static_cast<uint32>(grid.MaxRasterTiles()), limits.computeGroupCount[0],
                            limits.computeGroupCount[1]};
    const uint32 groupsX = HeterogeneousVolumeGridGroups(grid.topResolution.x);
    const uint32 groupsY = HeterogeneousVolumeGridGroups(grid.topResolution.y);
    const uint32 groupsZ = HeterogeneousVolumeGridGroups(grid.topResolution.z);
    TraceScopeName* const buildNames[HeterogeneousVolumeVoxelGridShaders::BuildCount] = {
        &HeterogeneousVolumeGridVoxelSizePassName, &HeterogeneousVolumeGridAllocatePassName,
        &HeterogeneousVolumeGridRasterTilesPassName, &HeterogeneousVolumeGridIndirectArgsPassName};
    const char* const buildLabels[HeterogeneousVolumeVoxelGridShaders::BuildCount] = {
        "voxel size", "allocation", "raster tile", "indirect argument"};
    for (uint32 index = 0; index < HeterogeneousVolumeVoxelGridShaders::BuildCount; ++index) {
        const bool single = index + 1 == HeterogeneousVolumeVoxelGridShaders::BuildCount;
        if (auto added = AddHeterogeneousVolumeGridDispatch(
                graph, cache, *shaders_, heterogeneousVolumeVoxelGrid_.buildEntries[index],
                *heterogeneousVolumeVoxelGrid_.buildMaps[index],
                HeterogeneousVolumeVoxelGridBuildBindingNames(), buildParameters, constants,
                single ? 1u : groupsX, single ? 1u : groupsY, single ? 1u : groupsZ,
                *buildNames[index], buildLabels[index]);
            !added) {
            return added;
        }
    }

    // 래스터(47.5f절 — 볼륨마다 간접 dispatch, 행 순서)다. 상수는 이 view translated 공간이다.
    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    const graphics::ResourceAccess srv = graphics::ResourceAccess::SrvCompute;
    const GraphBufferView writes[HeterogeneousVolumeGridWriteCount] = {
        top.write,      indirection.write, bottomAllocator.write, extinction.write,
        emission.write, scattering.write,  tiles.write,           tileAllocator.write};
    const Vec3d camera = view.view.cameraLocation;
    for (const HeterogeneousVolumeViewItem& item : grid.volumes) {
        MaterialGpu* material = PrepareMaterial(device, item.material);
        if (material == nullptr || !material->hasHeterogeneousVolume ||
            !material->hasHeterogeneousVolumeGridRasterize) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. CS가 없으면 여기서 한 번 알린다.
            if (material != nullptr && !material->heterogeneousVolumeGridFailureReported) {
                material->heterogeneousVolumeGridFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no heterogeneous volume "
                             "voxel grid shader (not a Volume material, no compute path or a "
                             "stale cook); the volume is left out of the voxel grid",
                             item.material.slot.index, item.material.slot.generation);
            }

            continue;
        }

        // 크기 0 축이라 역행렬이 없으면 래스터하지 않는다(빈 볼륨).
        const Mat4d toTranslated =
            item.desc.instanceToLocal * item.desc.localToWorld * Mat4d::Translation(-camera);
        if (!toTranslated.TryInverse()) {
            continue;
        }

        MaterialPassShaders& rasterize = material->heterogeneousVolumeGridRasterize;
        ComputePipelineRequest request;
        request.set = rasterize.computeSet;
        request.computeEntry = rasterize.computeEntry;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = HeterogeneousVolumeVoxelGridBindingNames();
        auto pipeline = cache.FindOrCreate(request);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            MaterialTextureBindingCapacity(material->textures.Size()));
        auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
            MaterialPagedTextureBindingCapacity(material->textures.Size()));
        auto* parameters = graph.AllocateParameters<MeshPassParameters>();
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (!drawMaterial || !textureBindings || !pagedBindings || parameters == nullptr ||
            !failures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        GraphPassAccesses accesses(graph);
        bool recorded = static_cast<bool>(pipeline);
        uint32 textureCount = 0;
        for (usize slot = 0; recorded && slot < material->textures.Size(); ++slot) {
            // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->textures[slot].IsNull()) {
                continue;
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, slot, material->textures[slot]);
            if (!texture) {
                recorded = false;
                break;
            }

            accesses.Texture(texture.Value(), srv);
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 bindSlot = rasterize.textureSlots[slot * MaterialStageCount + stage];
                if (bindSlot != NoMaterialBindingSlot) {
                    textureBindings.Value()[textureCount++] = MaterialTextureBinding{
                        MaterialBindStage(rasterize.compute, stage), bindSlot, texture.Value()};
                }
            }
        }

        // SVT는 desc 프레임이다(47.5g절 1 — 음수는 uint32로 범위 밖이라 없음 binding).
        uint32 pagedTextureCount = 0;
        const uint32 svtFrame = static_cast<uint32>(item.desc.sparseVolumeTextureFrame);
        recorded = recorded && AppendMaterialPagedTextureBindings(
                                   graph, accesses, srv, *material, rasterize, svtFrame,
                                   textureBindings.Value().Data(), textureCount,
                                   pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                                   .IsOk();
        if (!recorded) {
            if (!material->recordFailureReported) {
                material->recordFailureReported = true;
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} heterogeneous volume voxel grid "
                           "rasterization could not be recorded (pipeline: {Reason}); the volume "
                           "is left out of "
                           "the voxel grid",
                           item.material.slot.index, item.material.slot.generation,
                           cache.LastFailure().View());
            }

            continue;
        }

        // 장면 파라미터를 복사해 파란 잡음(jitter)을 바꾼다.
        *parameters = sceneParameters;
        parameters->systemTextures.blueNoise.texture = blueNoise;
        accesses.Texture(blueNoise, srv);
        if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
                .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
        }

        const GraphBufferView sceneBuffers[] = {sceneParameters.sceneResources.instanceData.view,
                                                sceneParameters.sceneResources.instanceIndices.view,
                                                sceneParameters.sceneResources.skinData.view,
                                                sceneParameters.sceneResources.morphDeltas.view,
                                                sceneParameters.sceneResources.clothVertices.view};
        for (const GraphBufferView buffer : sceneBuffers) {
            if (!buffer.IsNull()) {
                accesses.BufferView(buffer, srv);
            }
        }

        for (const GraphBufferView write : writes) {
            accesses.BufferView(write, graphics::ResourceAccess::UavCompute);
        }

        accesses.Buffer(arguments.Value(), graphics::ResourceAccess::IndirectArgs);
        MaterialDraw& bound = *drawMaterial.Value();
        bound.compute = rasterize.compute;
        bound.slotMap = rasterize.slotMap;
        bound.resourceMap = rasterize.resourceMap.Get();
        bound.textureSamplerSlots = rasterize.textureSamplerSlots.View();
        bound.constants = material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = rasterize.constantSlots[stage];
            bound.sharedWrapSlots[stage] = rasterize.sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = rasterize.sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        bound.pagedTextures = pagedBindings.Value().Data();
        bound.pagedTextureCount = pagedTextureCount;
        // 볼륨 상수(47.5f절 — 광원 목록·안개는 쓰지 않는다)와 hvGrid*(이 view translated)다.
        HeterogeneousVolumeConstants volumeConstants = MakeHeterogeneousVolumeConstants(
            item, settings, view.view, HeterogeneousVolumeLightingCache::Off,
            HeterogeneousVolumeDispatchFlags{}, false);
        volumeConstants.hvLights = {0u, 0u, 0u, 0u};
        volumeConstants.hvFog = {0.0f, 0.0f, 0.0f, 0.0f};
        volumeConstants.hvGridMin =
            HeterogeneousVolumeGridFloat4(grid.boundsMin - camera, options.homogeneousThreshold);
        volumeConstants.hvGridSize = HeterogeneousVolumeGridFloat4(gridSize, 0.0f);
        volumeConstants.hvGridTop = {
            static_cast<uint32>(grid.topResolution.x), static_cast<uint32>(grid.topResolution.y),
            static_cast<uint32>(grid.topResolution.z), static_cast<uint32>(voxels)};
        volumeConstants.hvGridControl = {
            static_cast<uint32>(options.bottomLevelResolution), options.indirection ? 1u : 0u,
            options.jitter ? jitterFrame + 1u : 0u, options.homogeneousAggregation ? 1u : 0u};
        const HeterogeneousVolumeBounds& bounds = item.worldBounds;
        volumeConstants.hvGridVolumeMin =
            HeterogeneousVolumeGridFloat4(bounds.origin - bounds.extent - camera, 0.0f);
        volumeConstants.hvGridVolumeMax =
            HeterogeneousVolumeGridFloat4(bounds.origin + bounds.extent - camera, 0.0f);

        HeterogeneousVolumeGridRasterizeRecord record(bindings);
        record.pipeline = pipeline.Value();
        record.material = drawMaterial.Value();
        record.constantMap = &material->heterogeneousVolumeGridRasterizeConstants;
        record.parameters = parameters;
        record.constants = volumeConstants;
        for (uint32 slot = 0; slot < HeterogeneousVolumeGridWriteCount; ++slot) {
            record.writes[slot] = writes[slot];
        }

        record.arguments = arguments.Value();
        record.failures = failures.Value();
        if (auto added = graph.AddPass(HeterogeneousVolumeGridRasterizePassName,
                                       GraphPassKind::Compute, GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteHeterogeneousVolumeGridRasterize(pass, record);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // majorant 격자(47.5f절 HV7b2 — UE BuildMajorantVoxelGrid)다. 꺼지면 원소 2를 0으로 지운
    // buffer(칸 하나)다. 쓰지 않는 입력은 null이다(셰이더가 읽지 않는다).
    const uint32 majorantCount = static_cast<uint32>(grid.MajorantCellCount());
    auto majorant = CreateHeterogeneousVolumeUintBuffer(graph, 2ull * majorantCount,
                                                        "HeterogeneousVolumeGridMajorant");
    if (!majorant) {
        return Result<void>::Failure(majorant.Error());
    }

    const auto majorantPass =
        [&](uint32 index, GraphBufferView input, GraphBufferView output, const IntVec3& inputSize,
            const IntVec3& outputSize, uint32 groupsX, uint32 groupsY, uint32 groupsZ,
            TraceScopeName& name, const char* label) noexcept -> Result<void> {
        auto* parameters =
            graph.AllocateParameters<HeterogeneousVolumeVoxelGridMajorantParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const bool cells = index == 0;
        parameters->heterogeneousVolumeMajorantTop.view = cells ? top.read : GraphBufferView{};
        parameters->heterogeneousVolumeMajorantIndirection.view =
            cells ? indirection.read : GraphBufferView{};
        parameters->heterogeneousVolumeMajorantExtinction.view =
            cells ? extinction.read : GraphBufferView{};
        parameters->heterogeneousVolumeMajorantInput.view = input;
        parameters->heterogeneousVolumeMajorantOutput.view = output;
        HeterogeneousVolumeVoxelGridMajorantConstants majorantConstants{};
        majorantConstants.majorantInput = {
            static_cast<uint32>(inputSize.x), static_cast<uint32>(inputSize.y),
            static_cast<uint32>(inputSize.z), cells && options.indirection ? 1u : 0u};
        majorantConstants.majorantOutput = {static_cast<uint32>(outputSize.x),
                                            static_cast<uint32>(outputSize.y),
                                            static_cast<uint32>(outputSize.z), 0u};
        return AddHeterogeneousVolumeGridDispatch(
            graph, cache, *shaders_, heterogeneousVolumeVoxelGrid_.majorantEntries[index],
            *heterogeneousVolumeVoxelGrid_.majorantMaps[index],
            HeterogeneousVolumeVoxelGridMajorantBindingNames(),
            static_cast<const HeterogeneousVolumeVoxelGridMajorantParameters*>(parameters),
            majorantConstants, groupsX, groupsY, groupsZ, name, label);
    };
    if (!options.majorant) {
        if (auto cleared =
                AddHeterogeneousVolumeGridClear(graph, majorant.Value().write, 0u, "majorant");
            !cleared) {
            return cleared;
        }
    } else {
        if (auto added = majorantPass(0, GraphBufferView{}, majorant.Value().write,
                                      grid.topResolution, grid.topResolution, groupsX, groupsY,
                                      groupsZ, HeterogeneousVolumeGridMajorantPassName, "majorant");
            !added) {
            return added;
        }

        // 4³ 묶음 max 줄이기(축 하나라도 > 1인 동안 — 47.5f절 결정)와 칸 0 복사다.
        IntVec3 dimensions = grid.topResolution;
        GraphBufferView input = majorant.Value().read;
        bool reduced = false;
        while (options.majorantMax && (dimensions.x > 1 || dimensions.y > 1 || dimensions.z > 1)) {
            const IntVec3 next(static_cast<int32>(HeterogeneousVolumeGridGroups(dimensions.x)),
                               static_cast<int32>(HeterogeneousVolumeGridGroups(dimensions.y)),
                               static_cast<int32>(HeterogeneousVolumeGridGroups(dimensions.z)));
            auto reducedBuffer = CreateHeterogeneousVolumeUintBuffer(
                graph,
                2ull * static_cast<uint64>(next.x) * static_cast<uint64>(next.y) *
                    static_cast<uint64>(next.z),
                "HeterogeneousVolumeGridMajorantReduced");
            if (!reducedBuffer) {
                return Result<void>::Failure(reducedBuffer.Error());
            }

            if (auto added = majorantPass(1, input, reducedBuffer.Value().write, dimensions, next,
                                          static_cast<uint32>(next.x), static_cast<uint32>(next.y),
                                          static_cast<uint32>(next.z),
                                          HeterogeneousVolumeGridMajorantDownsamplePassName,
                                          "majorant downsample");
                !added) {
                return added;
            }

            input = reducedBuffer.Value().read;
            dimensions = next;
            reduced = true;
        }

        if (reduced) {
            if (auto added =
                    majorantPass(2, input, majorant.Value().write, dimensions, dimensions, 1u, 1u,
                                 1u, HeterogeneousVolumeGridMajorantCopyPassName, "majorant copy");
                !added) {
                return added;
            }
        }
    }

    out.top = top.read;
    out.indirection = indirection.read;
    out.extinction = extinction.read;
    out.emission = emission.read;
    out.scattering = scattering.read;
    out.majorant = majorant.Value().read;
    out.majorantCount = majorantCount;
    return Result<void>::Success();
}

Result<GraphBufferView> RendererGpu::AddHeterogeneousVolumeVoxelGridShadowMap(
    RenderGraph& graph, PipelineCache& cache, const RenderViewResult& view,
    const HeterogeneousVolumeVoxelGridResources& grid, GraphBufferView lightData,
    GraphTexture blueNoise, uint32 recordOffset, uint32 width, uint32 height, uint32 faces,
    uint64 listElements, float cameraTraceDistance) noexcept {
    using ResultType = Result<GraphBufferView>;
    if (grid.top.IsNull() || !heterogeneousVolumeVoxelGrid_.IsOpen()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const HeterogeneousVolumeVoxelGrid& voxelGrid = renderer_->GetHeterogeneousVolumeVoxelGrid();
    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    auto list = CreateHeterogeneousVolumeUintBuffer(graph, listElements,
                                                    "HeterogeneousVolumeGridShadowList");
    if (!list) {
        return ResultType::Failure(list.Error());
    }

    auto* parameters = graph.AllocateParameters<HeterogeneousVolumeVoxelGridShadowParameters>();
    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    parameters->heterogeneousVolumeGridShadowData.view = lightData;
    parameters->heterogeneousVolumeGridTopInput.view = grid.top;
    parameters->heterogeneousVolumeGridIndirectionInput.view = grid.indirection;
    parameters->heterogeneousVolumeGridExtinctionInput.view = grid.extinction;
    parameters->heterogeneousVolumeGridBlueNoise.texture = blueNoise;
    parameters->heterogeneousVolumeGridShadowList.view = list.Value().write;
    // root 상수(47.5f절 — 이 view translated 공간)다.
    const HeterogeneousVolumeVoxelGridOptions& options = voxelGrid.options;
    HeterogeneousVolumeVoxelGridShadowConstants constants{};
    constants.shadowGridMin = HeterogeneousVolumeGridFloat4(
        voxelGrid.boundsMin - view.view.cameraLocation, options.stepSize);
    constants.shadowGridSize =
        HeterogeneousVolumeGridFloat4(voxelGrid.boundsMax - voxelGrid.boundsMin,
                                      static_cast<float>(math::Max(settings.maxStepCount, 1)));
    constants.shadowGridTop = {static_cast<uint32>(voxelGrid.topResolution.x),
                               static_cast<uint32>(voxelGrid.topResolution.y),
                               static_cast<uint32>(voxelGrid.topResolution.z),
                               static_cast<uint32>(options.bottomLevelResolution) |
                                   ((options.indirection ? 1u : 0u) << 8)};
    constants.shadowGridControl = {recordOffset, settings.jitter ? 1u : 0u,
                                   settings.shadowUseAvsmCompression ? 1u : 0u,
                                   view.view.frameIndex % 8u};
    constants.shadowGridError = {math::Max(settings.shadowAbsoluteErrorThreshold, 0.0f),
                                 math::Max(settings.shadowRelativeErrorThreshold, 0.0f),
                                 cameraTraceDistance, 0.0f};
    constants.shadowGridJitter = {view.view.temporalJitter.x, view.view.temporalJitter.y, 0.0f,
                                  0.0f};
    if (auto added = AddHeterogeneousVolumeGridDispatch(
            graph, cache, *shaders_, heterogeneousVolumeVoxelGrid_.shadowEntry,
            *heterogeneousVolumeVoxelGrid_.shadowMap,
            HeterogeneousVolumeVoxelGridShadowBindingNames(),
            static_cast<const HeterogeneousVolumeVoxelGridShadowParameters*>(parameters), constants,
            HeterogeneousVolumeGroups(static_cast<int32>(width)),
            HeterogeneousVolumeGroups(static_cast<int32>(height)), faces,
            HeterogeneousVolumeGridShadowMapPassName, "shadow map");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(list.Value().read);
}

Result<void> RendererGpu::AddHeterogeneousVolumeVoxelGridDebug(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures, const RenderViewResult& view,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    GraphTexture blueNoise, GraphTexture sceneDepth, GraphTextureView output, int32 mode,
    int32 downsampleFactor, HeterogeneousVolumeVoxelGridResources& voxelGrid) noexcept {
    if (sceneDepth.IsNull() || output.IsNull() || mode < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!heterogeneousVolumeVoxelGrid_.IsOpen()) {
        if (!heterogeneousVolumeVoxelGridDebugMissingReported_) {
            heterogeneousVolumeVoxelGridDebugMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volume voxel grid debug view needs the voxel grid "
                         "compute shaders (recook the engine shaders); the debug view is empty "
                         "(reported once)");
        }

        return Result<void>::Success();
    }

    // 격자는 장면 렌더마다 하나다(격자 맵을 그린 view가 없었으면 이 view가 만든다).
    if (!voxelGrid.built) {
        if (auto built = AddHeterogeneousVolumeVoxelGridPasses(
                device, handles, graph, cache, importedTextures, view, sceneParameters, bindings,
                blueNoise, renderer_->GetHeterogeneousVolumeVoxelGrid(),
                view.constants.stateFrameIndex, voxelGrid);
            !built) {
            return built;
        }
    }

    // 빈 격자(그림자 pipeline 0 포함)·장치 상한이면 지운 타깃이 결과다(휘도 0·T = 1).
    if (voxelGrid.top.IsNull()) {
        return Result<void>::Success();
    }

    ComputePipelineRequest request;
    request.set = shaders_;
    request.computeEntry = heterogeneousVolumeVoxelGrid_.debugEntry;
    request.state.drawConstantBytes = sizeof(HeterogeneousVolumeVoxelGridDebugConstants);
    request.state.bindings = HeterogeneousVolumeVoxelGridDebugBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume voxel grid debug pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto* parameters = graph.AllocateParameters<HeterogeneousVolumeVoxelGridDebugParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->heterogeneousVolumeGridDebugDepth.texture = sceneDepth;
    parameters->heterogeneousVolumeGridDebugTop.view = voxelGrid.top;
    parameters->heterogeneousVolumeGridDebugIndirection.view = voxelGrid.indirection;
    parameters->heterogeneousVolumeGridDebugExtinction.view = voxelGrid.extinction;
    parameters->heterogeneousVolumeGridDebugEmission.view = voxelGrid.emission;
    parameters->heterogeneousVolumeGridDebugScattering.view = voxelGrid.scattering;
    parameters->heterogeneousVolumeGridDebugMajorant.view = voxelGrid.majorant;
    parameters->heterogeneousVolumeGridDebugOutput.view = output;
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridDebugParameters>(),
            parameters, heterogeneousVolumeVoxelGrid_.debugMap.Get());
        !collected) {
        return collected;
    }

    // root 상수(47.5f절 — 이 view translated 공간)다.
    const HeterogeneousVolumeVoxelGrid& grid = renderer_->GetHeterogeneousVolumeVoxelGrid();
    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    const HeterogeneousVolumeVoxelGridOptions& options = grid.options;
    const uint32 factor = static_cast<uint32>(math::Max(downsampleFactor, 1));
    HeterogeneousVolumeGridDebugRecord debug(bindings);
    debug.slotMap = heterogeneousVolumeVoxelGrid_.debugSlotMap;
    debug.resourceMap = heterogeneousVolumeVoxelGrid_.debugMap.Get();
    debug.parameters = parameters;
    debug.pipeline = pipeline.Value();
    debug.constants.debugGridMin = HeterogeneousVolumeGridFloat4(
        grid.boundsMin - view.view.cameraLocation, settings.maxTraceDistance);
    debug.constants.debugGridSize =
        HeterogeneousVolumeGridFloat4(grid.boundsMax - grid.boundsMin, 0.0f);
    debug.constants.debugGridTop = {static_cast<uint32>(grid.topResolution.x),
                                    static_cast<uint32>(grid.topResolution.y),
                                    static_cast<uint32>(grid.topResolution.z),
                                    static_cast<uint32>(options.bottomLevelResolution) |
                                        ((options.indirection ? 1u : 0u) << 8)};
    debug.constants.debugControl = {static_cast<uint32>(mode), factor, voxelGrid.majorantCount,
                                    view.constants.stateFrameIndex};
    debug.groupsX = HeterogeneousVolumeGroups(
        static_cast<int32>((static_cast<uint32>(view.view.renderSize.x) + factor - 1) / factor));
    debug.groupsY = HeterogeneousVolumeGroups(
        static_cast<int32>((static_cast<uint32>(view.view.renderSize.y) + factor - 1) / factor));
    debug.failures = failures.Value();
    auto added =
        graph.AddPass(HeterogeneousVolumeGridDebugPassName, GraphPassKind::Compute,
                      GraphPassFlags::None, accesses, [debug](GraphPassContext& pass) noexcept {
                          ExecuteHeterogeneousVolumeGridDebug(pass, debug);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
