#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainFrame.h>
#include <Renderer/TerrainVoxels.h>
#include <Renderer/TerrainVoxelsGpu.h>
#include <Renderer/TerrainVoxelTracker.h>
#include <Renderer/VoxelConeTracingGpu.h>
#include <Renderer/VoxelMeshTracker.h>

// VoxelConeTracing voxel 자원의 렌더러 쪽이다(Docs/Design/Renderer 36.5절 VC2b): view마다 clipmap
// 갱신 페이지를 brick atlas에 voxel화하고 페이지 표를 올린다.
namespace rocks::render {

namespace {

// view의 결정 GI가 VoxelConeTracing인가다(36.4a절 — 낮춤 경고와 같은 능력으로 결정한다).
bool RequestsVoxelConeTracing(const RenderViewResult& view,
                              const IndirectLightingCaps& caps) noexcept {
    return ResolveIndirectLightingMethods(view.view.post, view.view.renderPath, caps).gi ==
           DynamicGiMethod::VoxelConeTracing;
}

// 이번 프레임에 radiance를 추적해 화면 확산 irradiance를 쓰는가다(모드 ≥ 1 — 36.4b절 VC4c).
bool TracesVoxelRadiance(const VoxelConeTracingViewState& state) noexcept {
    return state.settings.integrationMode >= 1 && !state.frameRadiance.IsNull();
}

// 갱신 brick이 동적 층인가(brick pool 뒤 ¼)다.
bool VoxelBrickDynamic(const VoxelConeTracingSettings& settings, uint32 brick) noexcept {
    return brick >= VoxelDynamicFirstBrick(settings);
}

// 지형 행을 단계 level의 페이지 상자 page에 voxel로 넣는가다(45.2.12절 TNR1d3c).
bool VoxelizesTerrainRow(const TerrainVoxelRow& row, uint32 level,
                         const VoxelBounds& page) noexcept {
    return (row.levels & (1u << level)) != 0 && OverlapsVoxelBounds(row.bounds, page);
}

VoxelBounds VoxelPageBounds(const VoxelConeTracingSettings& settings, uint32 level,
                            const IntVec3& page) noexcept {
    const double size = VoxelPageSizeOfLevel(settings, level);
    const Vec3d min(static_cast<double>(page.x) * size, static_cast<double>(page.y) * size,
                    static_cast<double>(page.z) * size);
    return VoxelBounds{min, min + Vec3d(size, size, size)};
}

// 인스턴스 하나의 행렬을 셰이더가 읽는 배치로 바꾼다.
VoxelizeInstance MakeVoxelizeInstance(const VoxelLocalToVoxel& localToVoxel) noexcept {
    VoxelizeInstance instance;
    for (uint32 index = 0; index < 3; ++index) {
        const Vec4d& row = localToVoxel.rows[index];
        instance.rows[index] = {static_cast<float>(row.x), static_cast<float>(row.y),
                                static_cast<float>(row.z), static_cast<float>(row.w)};
    }

    return instance;
}

// 장면 행 하나의 voxel화 section을 넣는다. section은 index 구간 말고 모두 채운 값이다. 항목은
// section 순이다(같은 section의 depth 항목은 하나만 쓴다).
Result<void> AppendVoxelizeSections(Span<const DrawItemKey> items, const RenderMesh& mesh,
                                    VoxelizeSection section,
                                    Array<VoxelizeSection>& sections) noexcept {
    uint32 lastSection = 0xFFFF'FFFFu;
    for (const DrawItemKey& item : items) {
        if (!VoxelMeshTracker::IsVoxelizedItem(item) || item.section == lastSection ||
            item.section >= mesh.sections.Size() || mesh.sections[item.section].indexCount == 0) {
            continue;
        }

        lastSection = item.section;
        section.firstIndex = mesh.sections[item.section].firstIndex;
        section.triangleCount = mesh.sections[item.section].indexCount / 3;
        if (auto pushed = sections.TryPushBack(section); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// row가 GPU 행을 기다린다고 적는다. 이미 적은 행이면 그대로다.
Result<void> NoteWaitingVoxelRow(VoxelConeTracingViewState& state, uint32 row,
                                 uint32 generation) noexcept {
    for (const VoxelConeTracingViewState::WaitingRow& waiting : state.waitingRows) {
        if (waiting.row == row && waiting.generation == generation) {
            return Result<void>::Success();
        }
    }

    return state.waitingRows.TryPushBack(VoxelConeTracingViewState::WaitingRow{row, generation});
}

void RetireVoxelHandle(RenderHandle& handle, Array<RenderHandle>& retired) noexcept {
    if (handle.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(handle); !pushed) {
        Log::Error(LogRenderer,
                   "Voxel cone tracing handle {Index} could not be handed back for retire: "
                   "{Error}",
                   handle.slot.index, ErrorCodeName(pushed.Error()));
    }

    handle = RenderHandle{};
}

} // namespace

void RendererGpu::ReleaseVoxelViews(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<VoxelConeTracingViewState>& state : buffers.voxelViews) {
        RetireVoxelHandle(state->atlas, retired);
        RetireVoxelHandle(state->pageTable, retired);
        for (RenderHandle& material : state->materialAtlases) {
            RetireVoxelHandle(material, retired);
        }

        RetireVoxelHandle(state->radianceAtlas, retired);
        RetireVoxelHandle(state->directRadianceAtlas, retired);
        RetireVoxelHandle(state->directionalOdd, retired);
        RetireVoxelHandle(state->directionalEven, retired);
        RetireVoxelHandle(state->historyLighting, retired);
        RetireVoxelHandle(state->historySpecular, retired);
        RetireVoxelHandle(state->historyDepth, retired);
    }

    buffers.voxelViews.Clear();
}

Result<void> RendererGpu::AddVoxelConeTracingPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, SceneBuffers& buffers, const RenderScene& scene, const GpuScene& gpuScene,
    Array<ImportedBuffer>& imported, Array<ImportedTexture>& importedTextures,
    Array<RenderHandle>& retired) noexcept {
    const Span<const RenderViewResult> views = renderer_->Views();
    const IndirectLightingCaps& caps = renderer_->GetIndirectLightingCaps();
    // 이번 그래프 자원은 아래에서 다시 채운다(앞 그래프 값을 쓰지 않는다).
    for (UniquePtr<VoxelConeTracingViewState>& state : buffers.voxelViews) {
        state->frameAtlas = GraphTexture{};
        state->framePageTable = GraphTexture{};
        for (GraphTexture& material : state->frameMaterial) {
            material = GraphTexture{};
        }

        state->frameRadiance = GraphTexture{};
    }

    // 이번 프레임에 요청하지 않은 view의 상태는 버린다(UE view 상태처럼 — 다시 요청하면 새로
    // 만든다).
    for (usize index = 0; index < buffers.voxelViews.Size();) {
        VoxelConeTracingViewState& state = *buffers.voxelViews[index];
        bool wanted = false;
        for (const RenderViewResult& view : views) {
            wanted = wanted || (view.view.id == state.view && RequestsVoxelConeTracing(view, caps));
        }

        if (wanted) {
            ++index;
            continue;
        }

        RetireVoxelHandle(state.atlas, retired);
        RetireVoxelHandle(state.pageTable, retired);
        for (RenderHandle& material : state.materialAtlases) {
            RetireVoxelHandle(material, retired);
        }

        RetireVoxelHandle(state.radianceAtlas, retired);
        RetireVoxelHandle(state.directRadianceAtlas, retired);
        RetireVoxelHandle(state.directionalOdd, retired);
        RetireVoxelHandle(state.directionalEven, retired);
        RetireVoxelHandle(state.historyLighting, retired);
        RetireVoxelHandle(state.historySpecular, retired);
        RetireVoxelHandle(state.historyDepth, retired);
        (void)buffers.voxelViews.TryRemoveAt(index);
    }

    bool requested = false;
    for (const RenderViewResult& view : views) {
        requested = requested || RequestsVoxelConeTracing(view, caps);
    }

    if (!requested) {
        return Result<void>::Success();
    }

    if (!VoxelConeTracingDeviceSupported(device)) {
        if (!voxelDeviceReported_) {
            voxelDeviceReported_ = true;
            Log::Warning(LogRenderer, "Voxel cone tracing is requested but this device has no "
                                      "compute shaders or RGBA8 3D storage textures; scenes are "
                                      "not voxelized");
        }

        return Result<void>::Success();
    }

    if (!voxelizeOpen_) {
        if (!voxelizeMissingReported_) {
            voxelizeMissingReported_ = true;
            Log::Error(LogRenderer, "Voxel cone tracing is requested but the engine shader set "
                                    "has no voxelization shaders (an old cook); scenes are not "
                                    "voxelized");
        }

        return Result<void>::Success();
    }

    const VoxelConeTracingSettings& settings = desc_.voxelConeTracing;
    if (const char* invalid = ValidateVoxelConeTracingSettings(settings); invalid != nullptr) {
        if (!voxelSettingsReported_) {
            voxelSettingsReported_ = true;
            Log::Error(LogRenderer,
                       "Voxel cone tracing settings are invalid ({Reason}); scenes are not "
                       "voxelized",
                       invalid);
        }

        return Result<void>::Success();
    }

    // 메시와 지형의 셰이더는 함께 쿠킹된다. 지형 것만 없으면(옛 쿠킹) 지형을 통째로 빼서 재질이나
    // 그림자만 들어가지 않게 한다.
    if (!voxelizeTerrainOpen_ && scene.Terrains().LiveCount() != 0 &&
        !voxelizeTerrainMissingReported_) {
        voxelizeTerrainMissingReported_ = true;
        Log::Error(LogRenderer, "Voxel cone tracing is requested but the engine shader set has no "
                                "terrain voxelization shader (an old cook); terrain is left out of "
                                "voxel cone tracing");
    }

    for (const RenderViewResult& view : views) {
        if (!RequestsVoxelConeTracing(view, caps)) {
            continue;
        }

        VoxelConeTracingViewState* state = nullptr;
        for (UniquePtr<VoxelConeTracingViewState>& entry : buffers.voxelViews) {
            if (entry->view == view.view.id) {
                state = entry.Get();
            }
        }

        if (state == nullptr) {
            auto made = UniquePtr<VoxelConeTracingViewState>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->view = view.view.id;
            state = made.Value().Get();
            if (auto pushed = buffers.voxelViews.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        // 재질 voxel화(36.4b절 VC4a)는 머티리얼 집합과 모으기 셰이더가 있을 때다. 한 프레임 갱신
        // 수는 slice 대상 높이(갱신마다 타일 행 셋 × 16)가 장치 2D 한도 안이어야 한다.
        const uint32 materialUpdateLimit =
            voxelGatherOpen_ && project_ != nullptr
                ? device.Caps().limits.textureSize2D / (VoxelBrickSize * VoxelSliceRowsPerUpdate)
                : 0u;
        if (auto added = AddVoxelViewPasses(device, handles, graph, cache, scene, gpuScene,
                                            view.view.cameraLocation, materialUpdateLimit, *state,
                                            imported, importedTextures, retired);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelViewPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, const RenderScene& scene, const GpuScene& gpuScene, const Vec3d& camera,
    uint32 materialUpdateLimit, VoxelConeTracingViewState& state, Array<ImportedBuffer>& imported,
    Array<ImportedTexture>& importedTextures, Array<RenderHandle>& retired) noexcept {
    const VoxelConeTracingSettings& settings = desc_.voxelConeTracing;
    const bool materialVoxels = materialUpdateLimit > 0;
    state.camera = camera;
    // atlas가 없거나(처음·장치 자원이 끊김) 배치가 바뀌면 새로 만들고 clipmap을 다시 설정한다(점유
    // 페이지가 모두 dirty가 된다 — 새 atlas 내용은 voxel화 전에 읽히지 않는다).
    // 재질 atlas가 있는가가 지금 재질 voxel화와 다르면(머티리얼 집합이 붙거나 떨어짐) 다시 만든다.
    bool rebuild = state.incomplete || state.atlas.IsNull() ||
                   !SameVoxelClipmapLayout(state.settings, settings) ||
                   state.materialAtlases[0].IsNull() == materialVoxels;
    if (!rebuild) {
        auto atlasState = handles.State(state.atlas);
        rebuild = !atlasState || atlasState.Value() != RenderResourceState::Ready;
        for (const RenderHandle material : state.materialAtlases) {
            if (!rebuild && !material.IsNull()) {
                auto materialState = handles.State(material);
                rebuild = !materialState || materialState.Value() != RenderResourceState::Ready;
            }
        }
    }

    // 옛 handle(atlas·페이지 표·재질 셋)을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다.
    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 2 + VoxelMaterialAtlasCount);
        !reserved) {
        return reserved;
    }

    // 아래 어디서든 실패하면 고른 페이지를 만들지 못했을 수 있다. 끝까지 가야 내린다.
    state.incomplete = true;
    if (rebuild) {
        // 정적 층은 brick pool 앞 ¾, 동적 층은 뒤 ¼이다(36.6c절 BW5c).
        const uint32 dynamicFirst = VoxelDynamicFirstBrick(settings);
        if (auto configured = state.clipmap.Configure(settings, 0, dynamicFirst); !configured) {
            return configured;
        }

        if (auto configured = state.moving.Configure(settings, dynamicFirst,
                                                     VoxelBrickCapacity(settings) - dynamicFirst);
            !configured) {
            return configured;
        }
    }

    // 주입 결과를 이어 쓸 수 있는가(43.5a절 BW1 — 반사 1회만, 주입 셰이더가 읽는 설정이 같을 때)다.
    if (rebuild || settings.bounces != 1 || state.settings.bounces != 1 ||
        platform::AtomicLoad(&voxelInjectBindFailures_) != 0 ||
        settings.injectionMultiplier != state.settings.injectionMultiplier ||
        settings.emissiveMultiplier != state.settings.emissiveMultiplier ||
        settings.coneMaxLength != state.settings.coneMaxLength ||
        settings.relightBudget != state.settings.relightBudget) {
        state.validRadianceLevels = 0;
    } else if (state.validRadianceLevels != 0) {
        const auto status = handles.State(state.radianceAtlas);
        if (!status || status.Value() != RenderResourceState::Ready) {
            state.validRadianceLevels = 0;
        }
    }

    state.settings = settings;
    if (rebuild) {
        if (auto configured = state.meshes.Configure(settings); !configured) {
            return configured;
        }

        state.terrain.Clear();
        state.waitingRows.Clear();
    }

    // 지형은 표면이 지나는 페이지만 점유한다(45.2.12절 TNR1d3b — 늘 정적 층). 레코드가 없거나
    // heightmap이 준비되지 않은 행은 뺀다. 준비되면 새로 들어온 행과 같이 dirty가 된다.
    const RenderTerrainTable& terrains = scene.Terrains();
    const TerrainFrame& terrainFrame = renderer_->Terrain();
    if (auto sized = state.terrainReady.TryResize(terrainFrame.recordOfRow.Size()); !sized) {
        return sized;
    }

    for (usize row = 0; row < state.terrainReady.Size(); ++row) {
        bool ready = voxelizeTerrainOpen_ && terrainFrame.recordOfRow[row] != NoTerrainRecord;
        if (ready) {
            const auto status =
                handles.State(RenderHandle{terrains.Desc(static_cast<uint32>(row)).heightmap.slot});
            ready = status && status.Value() == RenderResourceState::Ready;
        }

        const uint8 value = ready ? 1 : 0;
        state.terrainShadowChanged = state.terrainShadowChanged || state.terrainReady[row] != value;
        state.terrainReady[row] = value;
    }

    if (auto updated =
            state.terrain.Update(terrains, renderer_->Materials(), settings,
                                 renderer_->TerrainVoxelLods(), state.terrainReady.View(), camera);
        !updated) {
        return updated;
    }

    // 메시는 인스턴스마다 닿는 페이지를 점유한다(55.5절 RSI3a).
    if (auto updated = state.meshes.Update(scene, camera); !updated) {
        return updated;
    }

    // 기다리던 GPU 행을 받은 행은 재질 voxel을 한 번 더 만든다.
    for (usize index = 0; index < state.waitingRows.Size();) {
        const VoxelConeTracingViewState::WaitingRow waiting = state.waitingRows[index];
        const bool isAlive = waiting.row < scene.RowCount() && scene.IsRowAlive(waiting.row) &&
                             scene.Generation(waiting.row) == waiting.generation;
        if (isAlive && !gpuScene.HasAllRows(scene, waiting.row)) {
            ++index;
            continue;
        }

        if (isAlive) {
            state.meshes.MarkRowStale(waiting.row);
        }

        state.waitingRows[index] = state.waitingRows.Last();
        (void)state.waitingRows.TryPopBack();
    }

    state.clipmap.Update(camera, {}, state.terrain.Pages(), state.meshes.Pages(false));
    state.moving.Update(camera, {}, {}, state.meshes.Pages(true));
    // 옛 페이지는 옛 층에서, 새 페이지는 새 층에서 다시 만든다(36.6c절 BW5c). 다시 만든 clipmap은
    // 점유 페이지가 이미 모두 dirty다.
    state.clipmap.MarkPages(state.meshes.Marks(false));
    state.moving.MarkPages(state.meshes.Marks(true));
    for (const TerrainVoxelChange& change : state.terrain.Changes()) {
        state.clipmap.MarkDirty(change.dirtyLevels, change.bounds.min, change.bounds.max);
        state.clipmap.MarkStale(change.staleLevels, change.bounds.min, change.bounds.max);
        state.terrainShadowChanged = state.terrainShadowChanged || change.dirtyLevels != 0;
    }

    state.seenSceneFrame = scene.LastFrame();
    // 동적 층이 먼저 max(1, 예산 ÷ 4)까지 가져가고 나머지를 정적 층이 쓴다(36.6c절 BW5c — 동적이
    // 굶지 않게). 두 층의 dirty 페이지를 먼저 고르고, 남는 예산을 같은 비율로 나눠 다시 만들 때가
    // 된 페이지를 고른다. 동적 갱신은 정적 갱신 뒤에 붙인다.
    const uint32 updateBudget = materialVoxels
                                    ? math::Min(settings.brickUpdatesPerFrame, materialUpdateLimit)
                                    : settings.brickUpdatesPerFrame;
    state.updates.Clear();
    state.movingUpdates.Clear();
    const auto left = [&]() noexcept {
        return updateBudget -
               static_cast<uint32>(state.updates.Size() + state.movingUpdates.Size());
    };
    const auto movingShare = [&]() noexcept {
        return math::Min(left(), math::Max(1u, left() / VoxelDynamicBrickDivisor));
    };
    state.moving.AppendDirtyUpdates(movingShare(), state.movingUpdates);
    state.clipmap.AppendDirtyUpdates(left(), state.updates);
    state.moving.AppendStaleUpdates(movingShare(), state.movingUpdates);
    state.clipmap.AppendStaleUpdates(left(), state.updates);
    if (auto appended = state.updates.TryAppend(state.movingUpdates.View()); !appended) {
        return appended;
    }

    // 직접광의 가시성 광선은 창을 벗어나면 더 넓은 단계를 읽는다(36.6a절 BW5a). 다른 페이지의
    // 그림자까지 바뀔 수 있어 갱신한 단계와 그보다 세밀한 단계 전체를 무효화한다. 다중 반사는
    // 단계 사이를 추적한다.
    uint32 changedLevels = state.clipmap.ChangedLevels() | state.moving.ChangedLevels();
    for (const VoxelPageUpdate& update : state.updates) {
        changedLevels |= 1u << update.level;
    }

    for (uint32 coarser = changedLevels >> 1; coarser != 0; coarser >>= 1) {
        changedLevels |= coarser;
    }

    // 시간 분할 재조명이면 직전 radiance가 맞던 단계는 유효로 두고 대기 표에 넣을 단계로 적는다
    // (36.6b절 BW5b — 주입 때 그 단계 brick을 표에 넣는다). 아니면 바뀐 단계를 무효화한다.
    if (settings.relightBudget != 0 && state.validRadianceLevels != 0) {
        state.relightLevels |= changedLevels & state.validRadianceLevels;
    } else {
        state.validRadianceLevels &= ~changedLevels;
    }

    // 이번 프레임 atlas(처음이면 새로 만들어 끝에 export, 아니면 import해 이어 쓴다)다. 새로 만들
    // 차례인데 voxel화할 페이지가 없으면(점유 없음) 만들지 않는다(쓰지 않은 텍스처를 내보내지
    // 않는다 — 다음 프레임에 다시 본다).
    GraphTexture atlas;
    const bool voxelize = !state.updates.IsEmpty();
    GraphTexture materials[VoxelMaterialAtlasCount] = {};
    static constexpr const char* MaterialAtlasNames[VoxelMaterialAtlasCount] = {
        "VoxelAlbedoAtlas", "VoxelNormalAtlas", "VoxelEmissiveAtlas"};
    if (rebuild && !voxelize) {
        RetireVoxelHandle(state.atlas, retired);
        for (RenderHandle& material : state.materialAtlases) {
            RetireVoxelHandle(material, retired);
        }
    } else if (rebuild) {
        auto created = graph.CreateTexture(VoxelBrickAtlasDesc(settings), "VoxelBrickAtlas");
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        atlas = created.Value();
        for (uint32 index = 0; materialVoxels && index < VoxelMaterialAtlasCount; ++index) {
            auto material = graph.CreateTexture(VoxelMaterialAtlasDesc(settings, index),
                                                MaterialAtlasNames[index]);
            if (!material) {
                return Result<void>::Failure(material.Error());
            }

            materials[index] = material.Value();
        }
    } else {
        auto importedAtlas = graph.ImportTexture(state.atlas, "VoxelBrickAtlas");
        if (!importedAtlas) {
            return Result<void>::Failure(importedAtlas.Error());
        }

        atlas = importedAtlas.Value();
        for (uint32 index = 0; materialVoxels && index < VoxelMaterialAtlasCount; ++index) {
            auto material =
                graph.ImportTexture(state.materialAtlases[index], MaterialAtlasNames[index]);
            if (!material) {
                return Result<void>::Failure(material.Error());
            }

            materials[index] = material.Value();
        }
    }

    // 갱신 페이지마다 brick clear와 겹친 행의 voxel화 section, 겹친 지형의 조각이다.
    state.sections.Clear();
    state.instances.Clear();
    state.origins.Clear();
    state.terrainDraws.Clear();
    const RenderMeshTable& meshes = renderer_->Meshes();
    for (const VoxelPageUpdate& update : state.updates) {
        const IntVec3 origin = VoxelBrickOrigin(settings, update.brick);
        if (auto pushed = state.origins.TryPushBack(origin); !pushed) {
            return pushed;
        }

        const VoxelBounds page = VoxelPageBounds(settings, update.level, update.page);
        // 갱신 페이지의 층 행만 그린다(36.6c절 BW5c).
        const bool dynamicLayer = VoxelBrickDynamic(settings, update.brick);
        // 지형은 늘 정적 층이다(45.2.12절 TNR1d3c).
        const Span<const TerrainVoxelRow> terrainRows =
            dynamicLayer ? Span<const TerrainVoxelRow>() : state.terrain.Rows();
        for (usize row = 0; row < terrainRows.Size(); ++row) {
            const TerrainVoxelRow& terrainRow = terrainRows[row];
            if (!VoxelizesTerrainRow(terrainRow, update.level, page)) {
                continue;
            }

            state.terrainPatches.Clear();
            if (auto appended = AppendTerrainVoxelPatches(
                    terrains.Desc(static_cast<uint32>(row)), terrainRow.lods[update.level],
                    settings, update.level, update.page, origin, state.terrainPatches);
                !appended) {
                return appended;
            }

            if (state.terrainPatches.IsEmpty()) {
                continue;
            }

            // Rows에는 heightmap이 Ready인 행만 있다.
            auto heightmap = ImportTextureOnce(device, handles, graph, importedTextures,
                                               RenderHandle{terrainRow.heightmap.slot});
            if (!heightmap) {
                return Result<void>::Failure(heightmap.Error());
            }

            for (const TerrainVoxelPatch& patch : state.terrainPatches) {
                if (auto pushed =
                        state.terrainDraws.TryPushBack(TerrainVoxelDraw{patch, heightmap.Value()});
                    !pushed) {
                    return pushed;
                }
            }
        }

        state.pageRows.Clear();
        state.pageInstances.Clear();
        if (auto appended = state.meshes.AppendPageRows(page, dynamicLayer, state.pageRows,
                                                        state.pageInstances);
            !appended) {
            return appended;
        }

        bool pending = false;
        for (const uint32 row : state.pageRows) {
            // GPU 행을 기다리는 인스턴스는 재질 voxel에서 빠진다(opacity는 GPU 행을 읽지 않는다).
            // 행을 받은 프레임에 다시 만들도록 적어 둔다.
            if (materialVoxels && !gpuScene.HasAllRows(scene, row)) {
                if (auto noted = NoteWaitingVoxelRow(state, row, scene.Generation(row)); !noted) {
                    return noted;
                }
            }

            const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
            const RenderVertexStreamDesc* position = nullptr;
            if (mesh != nullptr) {
                for (const RenderVertexStreamDesc& stream : mesh->streams) {
                    if (stream.location == RenderMeshPositionLocation) {
                        position = &stream;
                    }
                }
            }

            if (position == nullptr || position->format != graphics::VertexFormat::Float3) {
                if (!voxelMeshReported_) {
                    voxelMeshReported_ = true;
                    Log::Error(LogRenderer,
                               "Voxel cone tracing skips render mesh {Index}:{Generation}: it has "
                               "no Float3 position stream",
                               scene.Mesh(row).slot.index, scene.Mesh(row).slot.generation);
                }

                continue;
            }

            const RenderHandle vertexHandle{position->buffer.slot};
            const RenderHandle indexHandle{mesh->indices.buffer.slot};
            auto vertexState = handles.State(vertexHandle);
            auto indexState = handles.State(indexHandle);
            if (!vertexState || !indexState || vertexState.Value() != RenderResourceState::Ready ||
                indexState.Value() != RenderResourceState::Ready) {
                // 메시가 준비되면 이 페이지를 다시 만든다.
                pending = true;
                continue;
            }

            auto vertices = ImportBufferOnce(graph, imported, vertexHandle, "MeshVertices");
            auto indices = ImportBufferOnce(graph, imported, indexHandle, "MeshIndices");
            if (!vertices || !indices) {
                return Result<void>::Failure(!vertices ? vertices.Error() : indices.Error());
            }

            VoxelizeSection section;
            section.vertices = vertices.Value();
            section.indices = indices.Value();
            section.positionOffset = position->offset;
            section.positionStride = position->stride;
            section.indexOffset = mesh->indices.offset;
            section.indexBytes = mesh->indices.format == graphics::IndexFormat::UInt32 ? 4u : 2u;
            section.brickOrigin = origin;
            section.firstInstance = static_cast<uint32>(state.instances.Size());
            Result<void> placed = Result<void>::Success();
            const auto appendInstance = [&](const Mat4d& localToWorld) noexcept {
                if (placed) {
                    placed =
                        state.instances.TryPushBack(MakeVoxelizeInstance(ComputeVoxelLocalToVoxel(
                            settings, update.level, update.page, localToWorld)));
                }
            };
            // 묶음의 자리는 상자가 이 페이지에 닿는 것만이다(AppendPageRows).
            if (const RenderInstanceGroup* group = scene.InstanceGroup(row); group != nullptr) {
                ForEachDrawnChunk(
                    *group, &state.pageInstances, row,
                    [&](uint32 chunk, uint32, uint64 slots) noexcept {
                        for (uint64 bits = group->OccupiedMask(chunk) & slots; bits != 0;
                             bits &= bits - 1) {
                            const uint32 slot =
                                chunk * InstanceChunkSlots +
                                static_cast<uint32>(
                                    platform::PlatformMath::CountTrailingZeros64(bits));
                            appendInstance(
                                InstanceWorldMatrix(group->Local(slot), scene.LocalToWorld(row)));
                        }
                    });
            } else {
                appendInstance(scene.LocalToWorld(row));
            }

            if (!placed) {
                return placed;
            }

            section.instanceCount =
                static_cast<uint32>(state.instances.Size()) - section.firstInstance;
            if (auto appended =
                    AppendVoxelizeSections(scene.DrawItems(row), *mesh, section, state.sections);
                !appended) {
                return appended;
            }
        }

        if (pending) {
            (dynamicLayer ? state.moving : state.clipmap).MarkPageDirty(update.level, update.page);
        }
    }

    state.sectionCount = 0;
    for (const VoxelizeSection& section : state.sections) {
        state.sectionCount += section.instanceCount;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    if (!state.origins.IsEmpty()) {
        if (auto added = AddVoxelClearBricksPass(graph, cache, *shaders_, voxelize_, atlas,
                                                 state.origins.View(), failures.Value());
            !added) {
            return added;
        }
    }

    if (!state.terrainDraws.IsEmpty()) {
        if (auto added = AddVoxelizeTerrainPass(graph, cache, *shaders_, voxelizeTerrain_, atlas,
                                                state.terrainDraws.View(), failures.Value());
            !added) {
            return added;
        }
    }

    if (!state.sections.IsEmpty()) {
        if (auto added = AddVoxelizeOpacityPass(graph, cache, *shaders_, voxelize_, atlas,
                                                state.sections.View(), state.instances.View(),
                                                failures.Value());
            !added) {
            return added;
        }
    }

    // 페이지 표를 올리고 export한다(VC3 추적이 읽는다 — 시험은 export handle을 읽는다).
    const usize texels = state.clipmap.PageTableTexelCount();
    auto table = graph.Arena().TryNewArray<uint32>(texels);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    // 두 층을 한 칸에 짠다(36.6c절 BW5c — 동적 층이 없으면 정적 brick 그대로).
    auto movingTable = graph.Arena().TryNewArray<uint32>(texels);
    if (!movingTable) {
        return Result<void>::Failure(movingTable.Error());
    }

    (void)state.clipmap.FillPageTable(table.Value());
    (void)state.moving.FillPageTable(movingTable.Value());
    for (usize texel = 0; texel < texels; ++texel) {
        table.Value()[texel] =
            VoxelPageTableEntry(table.Value()[texel], movingTable.Value()[texel]);
    }

    auto pageTable = graph.CreateTexture(VoxelPageTableDesc(settings), "VoxelPageTable");
    if (!pageTable) {
        return Result<void>::Failure(pageTable.Error());
    }

    if (auto uploaded = graph.UploadTexture(
            pageTable.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(table.Value().Data()),
                              texels * sizeof(uint32)));
        !uploaded) {
        return uploaded;
    }

    auto exportedTable = graph.ExportTexture(pageTable.Value());
    if (!exportedTable) {
        return Result<void>::Failure(exportedTable.Error());
    }

    // 위에서 자리를 잡았다.
    RetireVoxelHandle(state.pageTable, retired);
    state.pageTable = exportedTable.Value();
    state.framePageTable = pageTable.Value();
    state.frameAtlas = voxelize || !rebuild ? atlas : GraphTexture{};
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        state.frameMaterial[index] = materials[index];
    }

    if (rebuild && voxelize) {
        auto exportedAtlas = graph.ExportTexture(atlas);
        if (!exportedAtlas) {
            return Result<void>::Failure(exportedAtlas.Error());
        }

        RetireVoxelHandle(state.atlas, retired);
        state.atlas = exportedAtlas.Value();
        // 재질 atlas는 같은 그래프의 모으기 pass가 쓴다(AddScenePasses — 머티리얼 pass 기록 뒤).
        for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
            RetireVoxelHandle(state.materialAtlases[index], retired);
            if (materialVoxels) {
                auto exportedMaterial = graph.ExportTexture(materials[index]);
                if (!exportedMaterial) {
                    return Result<void>::Failure(exportedMaterial.Error());
                }

                state.materialAtlases[index] = exportedMaterial.Value();
            }
        }
    }

    state.incomplete = false;
    return Result<void>::Success();
}

VoxelConeTracingViewState* RendererGpu::FindVoxelView(SceneBuffers& buffers,
                                                      const RenderViewResult& view) const noexcept {
    if (!RequestsVoxelConeTracing(view, renderer_->GetIndirectLightingCaps())) {
        return nullptr;
    }

    for (UniquePtr<VoxelConeTracingViewState>& entry : buffers.voxelViews) {
        if (entry->view == view.view.id && !entry->framePageTable.IsNull()) {
            return entry.Get();
        }
    }

    return nullptr;
}

bool RendererGpu::DrawsVoxelDiffuse(SceneBuffers& buffers, const RenderViewResult& view,
                                    bool deferred, bool prepass) const noexcept {
    if (view.reflectionCapture || view.skyLightCapture || !voxelAmbientOcclusionOpen_ ||
        (!deferred && !prepass)) {
        return false;
    }

    const VoxelConeTracingViewState* state = FindVoxelView(buffers, view);
    return state != nullptr && TracesVoxelRadiance(*state);
}

Result<void> RendererGpu::AddVoxelAmbientOcclusion(
    RenderGraph& graph, PipelineCache& cache, SceneBuffers& buffers, const RenderViewResult& view,
    bool deferred, bool prepass, const SharedConstantBindings& bindings, GraphTexture depth,
    GraphTexture gbufferA, GraphTexture gbufferB, GraphTexture white, GraphTexture& screen,
    GraphTexture& irradiance, GraphTexture& specular, GraphTexture& translucencyVolume,
    Array<RenderHandle>& retired) noexcept {
    // voxel 자원이 없으면(요청하지 않음, 또는 장치 능력·셰이더·설정 — 그쪽이 이미 알렸다) 화면 AO를
    // 그대로 둔다.
    VoxelConeTracingViewState* state = FindVoxelView(buffers, view);
    if (state == nullptr) {
        return Result<void>::Success();
    }

    if (!deferred && !prepass) {
        if (!voxelAmbientOcclusionPrepassReported_) {
            voxelAmbientOcclusionPrepassReported_ = true;
            Log::Info(LogRenderer, "A Forward+ view uses voxel cone tracing, but the depth prepass "
                                   "is off; Forward+ screen AO needs the prepass depth, so the "
                                   "view is drawn without voxel ambient occlusion");
        }

        return Result<void>::Success();
    }

    if (!voxelAmbientOcclusionOpen_) {
        if (!voxelAmbientOcclusionMissingReported_) {
            voxelAmbientOcclusionMissingReported_ = true;
            Log::Error(LogRenderer, "A view uses voxel cone tracing, but the engine shader set has "
                                    "no voxel ambient occlusion shader (an old cook); the view is "
                                    "drawn without voxel ambient occlusion");
        }

        return Result<void>::Success();
    }

    VoxelAmbientOcclusionInputs inputs;
    inputs.depth = depth;
    inputs.gbufferA = deferred ? gbufferA : GraphTexture{};
    inputs.white = white;
    inputs.inputOcclusion = screen;
    inputs.atlas = state->frameAtlas;
    inputs.pageTable = state->framePageTable;
    // 모드 ≥ 1이면 radiance를 추적해 화면 irradiance를 쓴다(36.4b절 VC4c).
    inputs.radiance = state->frameRadiance;
    inputs.traceRadiance = TracesVoxelRadiance(*state);
    // 반사 cone(36.4d절 VC6)은 모드 2 Deferred만이다(Forward+는 VC7 — base pass 안 추적).
    constexpr uint32 SpecularIntegrationMode = 2;
    inputs.traceSpecular = deferred && state->settings.integrationMode >= SpecularIntegrationMode;
    inputs.gbufferB = deferred ? gbufferB : GraphTexture{};
    // 반투명 GI 볼륨(36.4e절 VC7a — 모드 ≥ 1, 두 경로)이다.
    inputs.translucencyVolume = state->settings.translucencyVolume;
    // 6방향 표본(36.6d절 BW5d — 이번 프레임 축소·이어 쓴 홀짝 텍스처가 있을 때)이다.
    inputs.directional = state->settings.directional && !state->frameDirectionalOdd.IsNull();
    inputs.directionalOdd = state->frameDirectionalOdd;
    inputs.directionalEven = state->frameDirectionalEven;
    // 시간 필터(36.4e절 VC7b): 직전 view 프레임의 같은 extent·사각형·모드 history만 이어
    // 쓴다(historyReset이면 끊는다). 이어 쓴 프레임 수가 회전 kernel의 n이다.
    const bool temporalOn = state->settings.temporalFilter;
    const bool continues = temporalOn && !state->historyLighting.IsNull() &&
                           !state->historySpecular.IsNull() && !state->historyDepth.IsNull() &&
                           !view.historyReset && state->historyFrame + 1 == state->seenSceneFrame &&
                           state->historyExtent == view.view.bufferSize &&
                           state->historyRectMin == view.view.viewRectMin &&
                           state->historyRectSize == view.view.renderSize &&
                           state->historyMode == state->settings.integrationMode;
    const uint32 temporalFrame = continues ? state->temporalFrame + 1 : 0u;
    inputs.rotation = temporalOn ? VoxelTemporalRotation(temporalFrame) : 0.0;
    inputs.temporal = continues;
    if (continues) {
        auto lighting = graph.ImportTexture(state->historyLighting, "VoxelHistoryLighting");
        auto historySpecular = graph.ImportTexture(state->historySpecular, "VoxelHistorySpecular");
        auto historyDepth = graph.ImportTexture(state->historyDepth, "VoxelHistoryDepth");
        if (!lighting || !historySpecular || !historyDepth) {
            return Result<void>::Failure(
                !lighting ? lighting.Error()
                          : (!historySpecular ? historySpecular.Error() : historyDepth.Error()));
        }

        inputs.historyLighting = lighting.Value();
        inputs.historySpecular = historySpecular.Value();
        inputs.historyDepth = historyDepth.Value();
        inputs.clipToPrevClip = view.clipToPrevClip;
        inputs.historyRectMin = state->historyRectMin;
        inputs.historyRectSize = state->historyRectSize;
    }

    if (!deferred && state->settings.integrationMode >= SpecularIntegrationMode &&
        !voxelForwardSpecularReported_) {
        voxelForwardSpecularReported_ = true;
        Log::Info(LogRenderer, "Voxel cone tracing reflections (integration mode 2) are drawn in "
                               "Deferred views only for now; Forward+ views use mode 1");
    }

    // 텍스처가 16장인 형식의 라이트맵 셰이더는 동적 확산 GI를 읽지 않는다(30.6.5절).
    if (!deferred && inputs.traceRadiance && !voxelBakedLightingReported_ &&
        renderer_->LightmapAtlases().LiveCount() > 0 && project_ != nullptr &&
        project_->Library().Facts().backend == shader::ShaderBackend::OpenGL) {
        voxelBakedLightingReported_ = true;
        Log::Info(LogRenderer, "Lightmapped objects keep their baked indirect lighting in "
                               "Forward+ views on OpenGL ES; voxel cone tracing lights the "
                               "other objects");
    }

    inputs.clipmap = &state->clipmap;
    inputs.settings = state->settings;
    inputs.cameraLocation = view.view.cameraLocation;
    inputs.extent = view.view.bufferSize;
    inputs.viewRectMin = view.view.viewRectMin;
    inputs.renderSize = view.view.renderSize;
    inputs.bindings = &bindings;
    inputs.bindFailures = &voxelAmbientOcclusionBindFailures_;
    auto output =
        AddVoxelAmbientOcclusionPass(graph, cache, *shaders_, voxelAmbientOcclusion_, inputs);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    screen = output.Value().occlusion;
    if (inputs.traceRadiance) {
        irradiance = output.Value().irradiance;
    }

    if (inputs.traceSpecular && inputs.traceRadiance) {
        specular = output.Value().specular;
    }

    if (!output.Value().translucencyVolume.IsNull()) {
        translucencyVolume = output.Value().translucencyVolume;
    }

    // 다음 프레임 history(36.4e절 VC7b — irradiance(a = V)·반사·device Z export, 직전 것 retire)다.
    if (auto reserved = retired.TryReserve(retired.Size() + 6); !reserved) {
        return reserved;
    }

    RetireVoxelHandle(state->historyLighting, retired);
    RetireVoxelHandle(state->historySpecular, retired);
    RetireVoxelHandle(state->historyDepth, retired);
    if (temporalOn) {
        auto lighting = graph.ExportTexture(output.Value().irradiance);
        auto historySpecular = graph.ExportTexture(output.Value().specular);
        auto historyDepth = graph.ExportTexture(output.Value().depth);
        state->historyLighting = lighting ? lighting.Value() : RenderHandle{};
        state->historySpecular = historySpecular ? historySpecular.Value() : RenderHandle{};
        state->historyDepth = historyDepth ? historyDepth.Value() : RenderHandle{};
        if (!lighting || !historySpecular || !historyDepth) {
            RetireVoxelHandle(state->historyLighting, retired);
            RetireVoxelHandle(state->historySpecular, retired);
            RetireVoxelHandle(state->historyDepth, retired);
            return Result<void>::Failure(
                !lighting ? lighting.Error()
                          : (!historySpecular ? historySpecular.Error() : historyDepth.Error()));
        }

        state->historyExtent = view.view.bufferSize;
        state->historyRectMin = view.view.viewRectMin;
        state->historyRectSize = view.view.renderSize;
        state->historyMode = state->settings.integrationMode;
        state->historyFrame = state->seenSceneFrame;
        state->temporalFrame = temporalFrame;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelInjection(RenderGraph& graph, PipelineCache& cache,
                                            const RenderScene& scene,
                                            VoxelConeTracingViewState& state,
                                            GraphTexture shadowAtlas,
                                            Array<RenderHandle>& retired) noexcept {
    const VoxelConeTracingSettings& settings = state.settings;
    state.injectedLevels = 0;
    // voxel 전용 태양 그림자(36.6e절 BW5e): 이 view의 VoxelSun view(단계마다 — CPU 그림자 frame이
    // 만들고 배치했다)다. 주입 자료는 camera 기준, 바뀐 단계 판정은 world 자료로 한다.
    VoxelSunLevel sunLevels[VoxelMaxLevels] = {};
    VoxelSunLevel sunWorld[VoxelMaxLevels] = {};
    bool sunViews = false;
    uint32 sunRow = 0;
    const Span<const RenderViewResult> views = renderer_->Views();
    for (usize viewIndex = 0; viewIndex < views.Size(); ++viewIndex) {
        if (views[viewIndex].view.id != state.view) {
            continue;
        }

        for (const ShadowViewSetup& setup : renderer_->Shadows().views) {
            if (setup.kind == ShadowViewKind::VoxelSun && setup.viewIndex == viewIndex &&
                setup.index < settings.levels) {
                sunLevels[setup.index] = MakeVoxelSunLevel(setup, state.camera);
                sunWorld[setup.index] = MakeVoxelSunLevel(setup, Vec3d(0.0, 0.0, 0.0));
                sunViews = true;
                sunRow = setup.lightRow;
            }
        }
    }

    bool sunFound = false;
    uint32 sunLightIndex = 0;
    Array<VoxelInjectLight> lights(*allocator_);
    const RenderLightTable& table = scene.Lights();
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        // 직접광을 구운 광원은 voxel에도 넣지 않는다(30.6.6절 RS7e1 — UE Lumen도 Static 광원을 받지
        // 않는다). 그래서 라이트맵을 끄는 view에서는 그 광원의 반사광도 없다(30.6.5절).
        if (!table.IsRowAlive(row) || table.Desc(row).directLightingBaked) {
            continue;
        }

        if (sunViews && row == sunRow) {
            sunFound = true;
            sunLightIndex = static_cast<uint32>(lights.Size());
        }

        const auto light = VoxelInjectLightFrom(table.Desc(row), table.LightingColor(row));
        if (lights.Size() >= state.injectedLights.Size() ||
            state.injectedLights[lights.Size()] != light) {
            state.validRadianceLevels = 0;
        }

        if (auto pushed = lights.TryPushBack(light); !pushed) {
            return pushed;
        }
    }

    if (lights.Size() != state.injectedLights.Size()) {
        state.validRadianceLevels = 0;
    }

    const uint32 allLevels = (1u << settings.levels) - 1u;
    // 태양 맵이 바뀐 단계와 그보다 세밀한 단계를 바뀐 단계로 둔다(36.6e절 BW5e — 켬·끔이 바뀌거나
    // 장면·그릴 수 있는 지형이 바뀌면 전 단계, 아니면 단계별 투영·해상도). 시간 분할 재조명이면
    // 대기 테이블로 간다.
    const bool sunActive = sunViews && sunFound;
    const uint64 invalidation = renderer_->PathTracingInvalidation();
    uint32 sunChanged = 0;
    if (sunActive != state.sunActive || (sunActive && invalidation != state.sunInvalidation) ||
        (sunActive && state.terrainShadowChanged)) {
        sunChanged = allLevels;
    } else if (sunActive) {
        for (uint32 level = 0; level < settings.levels; ++level) {
            if (sunWorld[level].resolution != state.sunWorld[level].resolution ||
                !(sunWorld[level].toClip == state.sunWorld[level].toClip)) {
                sunChanged |= (2u << level) - 1u;
            }
        }
    }

    state.sunActive = sunActive;
    state.sunInvalidation = invalidation;
    state.terrainShadowChanged = false;
    for (uint32 level = 0; level < VoxelMaxLevels; ++level) {
        state.sunWorld[level] = sunWorld[level];
    }

    if (settings.relightBudget != 0 && state.validRadianceLevels != 0) {
        state.relightLevels |= sunChanged & state.validRadianceLevels;
    } else {
        state.validRadianceLevels &= ~sunChanged;
    }

    state.injectedBricks = 0;
    if (state.validRadianceLevels != 0) {
        auto previous = graph.ImportTexture(state.radianceAtlas, "VoxelRadianceAtlas");
        if (!previous) {
            return Result<void>::Failure(previous.Error());
        }

        state.frameRadiance = previous.Value();
        if (state.validRadianceLevels == allLevels && state.relightLevels == 0 &&
            state.relight.Pending() == 0) {
            return Result<void>::Success();
        }
    }

    // 시간 분할 재조명(36.6b절 BW5b)은 직전 radiance를 이어 쓸 때만이다. 아니면 대기 표를 비우고
    // 단계 전체를 주입한다.
    const bool incremental = settings.relightBudget != 0 && !state.frameRadiance.IsNull();
    if (!incremental) {
        state.relight.Clear();
        state.relightLevels = 0;
    } else if (state.relight.Capacity() != VoxelBrickCapacity(settings)) {
        if (auto reset = state.relight.Reset(VoxelBrickCapacity(settings)); !reset) {
            return reset;
        }
    }

    Array<VoxelInjectBrick> bricks(*allocator_);
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    for (uint32 level = 0; level < settings.levels; ++level) {
        const bool valid = (state.validRadianceLevels & (1u << level)) != 0;
        const bool relight = incremental && (state.relightLevels & (1u << level)) != 0;
        if (valid && !relight) {
            continue;
        }

        const IntVec3 origin = state.clipmap.WindowOrigin(level);
        const VoxelClipmap* const layers[2] = {&state.clipmap, &state.moving};
        for (int32 z = 0; z < pages; ++z) {
            for (int32 y = 0; y < pages; ++y) {
                for (int32 x = 0; x < pages; ++x) {
                    const IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    // 두 층의 점유 brick이다(36.6c절 BW5c).
                    for (const VoxelClipmap* layer : layers) {
                        const uint32 brick = layer->BrickOf(level, page);
                        if (brick == VoxelNoBrick || !layer->IsOccupied(level, page)) {
                            continue;
                        }

                        if (valid && relight) {
                            (void)state.relight.Enqueue(VoxelPageUpdate{level, page, brick});
                            continue;
                        }

                        if (auto pushed = bricks.TryPushBack(VoxelInjectBrick{level, page, brick});
                            !pushed) {
                            return pushed;
                        }
                    }
                }
            }
        }
    }

    if (incremental) {
        state.relightLevels = 0;
        // 이번 프레임에 voxel화한 brick은 옛 빛을 읽지 않게 그 프레임에 주입한다.
        for (const VoxelPageUpdate& update : state.updates) {
            state.relight.Remove(update.brick);
            if (auto pushed =
                    bricks.TryPushBack(VoxelInjectBrick{update.level, update.page, update.brick});
                !pushed) {
                return pushed;
            }
        }

        // 나머지는 순환 cursor로 예산만큼 다시 주입한다(아직 그 페이지의 점유 brick인 것만).
        Array<VoxelPageUpdate> taken(*allocator_);
        const auto live = [](const void* user, const VoxelPageUpdate& entry) noexcept {
            const VoxelConeTracingViewState& view =
                *static_cast<const VoxelConeTracingViewState*>(user);
            const VoxelClipmap& map =
                VoxelBrickDynamic(view.settings, entry.brick) ? view.moving : view.clipmap;
            return map.BrickOf(entry.level, entry.page) == entry.brick &&
                   map.IsOccupied(entry.level, entry.page);
        };
        auto relit = state.relight.Take(settings.relightBudget, live, &state, taken);
        if (!relit) {
            return Result<void>::Failure(relit.Error());
        }

        for (const VoxelPageUpdate& entry : taken) {
            if (auto pushed =
                    bricks.TryPushBack(VoxelInjectBrick{entry.level, entry.page, entry.brick});
                !pushed) {
                return pushed;
            }
        }
    }

    state.injectedBricks = static_cast<uint32>(bricks.Size());

    if (bricks.IsEmpty()) {
        // 비어 있는 단계에는 읽을 brick이 없다. 새 할당은 TakeUpdates에서 무효화한다.
        if (!state.frameRadiance.IsNull()) {
            state.validRadianceLevels = allLevels;
        }

        return Result<void>::Success();
    }

    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 2); !reserved) {
        return reserved;
    }

    state.injectedLevels = allLevels & ~state.validRadianceLevels;
    VoxelInjectInputs inputs;
    inputs.destination = state.frameRadiance;
    inputs.opacity = state.frameAtlas;
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        inputs.materials[index] = state.frameMaterial[index];
    }

    inputs.pageTable = state.framePageTable;
    inputs.clipmap = &state.clipmap;
    inputs.settings = settings;
    inputs.camera = state.camera;
    inputs.lights = lights.View();
    inputs.bricks = bricks.View();
    inputs.bindFailures = &voxelInjectBindFailures_;
    inputs.sunDepth = shadowAtlas;
    if (sunActive) {
        inputs.sunLevels = Span<const VoxelSunLevel>(sunLevels, settings.levels);
        inputs.sunLightIndex = sunLightIndex;
    }

    auto radiance = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, inputs);
    if (!radiance) {
        return Result<void>::Failure(radiance.Error());
    }

    if (!inputs.destination.IsNull()) {
        state.validRadianceLevels = allLevels;
        return Result<void>::Success();
    }

    // bounce 전파(36.4c절 VC5 — bounces − 1번, ping-pong)다.
    GraphTexture latest = radiance.Value();
    const bool propagate = settings.bounces >= 2 && voxelInject_.bounceEntry != NoShaderSetEntry;
    if (settings.bounces >= 2 && !propagate && !voxelBounceMissingReported_) {
        voxelBounceMissingReported_ = true;
        Log::Error(LogRenderer, "Voxel cone tracing bounces need the voxel bounce shader (an old "
                                "cook); voxel radiance is drawn without bounces");
    }

    for (uint32 bounce = 1; propagate && bounce < settings.bounces; ++bounce) {
        inputs.directRadiance = radiance.Value();
        inputs.previousRadiance = latest;
        auto next = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, inputs);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        latest = next.Value();
    }

    auto exported = graph.ExportTexture(latest);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    // 위에서 자리를 잡았다.
    RetireVoxelHandle(state.radianceAtlas, retired);
    RetireVoxelHandle(state.directRadianceAtlas, retired);
    state.radianceAtlas = exported.Value();
    if (propagate) {
        auto exportedDirect = graph.ExportTexture(radiance.Value());
        if (!exportedDirect) {
            return Result<void>::Failure(exportedDirect.Error());
        }

        state.directRadianceAtlas = exportedDirect.Value();
    }

    state.frameRadiance = latest;
    if (settings.bounces == 1) {
        state.injectedLights = Move(lights);
        state.validRadianceLevels = allLevels;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelDirectional(RenderGraph& graph, PipelineCache& cache,
                                              VoxelConeTracingViewState& state,
                                              Array<RenderHandle>& retired) noexcept {
    state.frameDirectionalOdd = GraphTexture{};
    state.frameDirectionalEven = GraphTexture{};
    const VoxelConeTracingSettings& settings = state.settings;
    const bool wanted = settings.directional && settings.levels >= 2 &&
                        !state.frameRadiance.IsNull() && !state.frameAtlas.IsNull() &&
                        !state.framePageTable.IsNull();
    if (!wanted || !voxelReduceOpen_) {
        if (wanted && !voxelReduceMissingReported_) {
            voxelReduceMissingReported_ = true;
            Log::Error(LogRenderer, "Voxel cone tracing directional voxels are requested but the "
                                    "engine shader set has no reduction shader (an old cook); "
                                    "cones use isotropic voxels");
        }

        RetireVoxelHandle(state.directionalOdd, retired);
        RetireVoxelHandle(state.directionalEven, retired);
        return Result<void>::Success();
    }

    bool windowsSame = !state.directionalOdd.IsNull() && !state.directionalEven.IsNull();
    for (uint32 level = 0; windowsSame && level < settings.levels && level < 8; ++level) {
        windowsSame = state.directionalWindows[level] == state.clipmap.WindowOrigin(level);
    }

    if (windowsSame && state.injectedBricks == 0) {
        auto odd = graph.ImportTexture(state.directionalOdd, "VoxelDirectionalOdd");
        auto even = graph.ImportTexture(state.directionalEven, "VoxelDirectionalEven");
        if (!odd || !even) {
            return Result<void>::Failure(!odd ? odd.Error() : even.Error());
        }

        state.frameDirectionalOdd = odd.Value();
        state.frameDirectionalEven = even.Value();
        return Result<void>::Success();
    }

    auto odd = graph.CreateTexture(VoxelDirectionalDesc(settings, true), "VoxelDirectionalOdd");
    auto even = graph.CreateTexture(VoxelDirectionalDesc(settings, false), "VoxelDirectionalEven");
    if (!odd || !even) {
        return Result<void>::Failure(!odd ? odd.Error() : even.Error());
    }

    VoxelReduceInputs inputs;
    inputs.opacity = state.frameAtlas;
    inputs.pageTable = state.framePageTable;
    inputs.radiance = state.frameRadiance;
    inputs.clipmap = &state.clipmap;
    inputs.settings = settings;
    inputs.camera = state.camera;
    inputs.odd = odd.Value();
    inputs.even = even.Value();
    inputs.bindFailures = &voxelReduceBindFailures_;
    if (auto added = AddVoxelReduceDirectionalPasses(graph, cache, *shaders_, voxelReduce_, inputs);
        !added) {
        return added;
    }

    // 단계가 둘이면 짝수 텍스처는 쓰지 않은 자리다(표본이 읽지 않는다 — 이어 쓰기 판정을 위해 같이
    // 내보낸다).
    auto exportedOdd = graph.ExportTexture(odd.Value());
    auto exportedEven = graph.ExportTexture(even.Value());
    if (!exportedOdd || !exportedEven) {
        return Result<void>::Failure(!exportedOdd ? exportedOdd.Error() : exportedEven.Error());
    }

    RetireVoxelHandle(state.directionalOdd, retired);
    RetireVoxelHandle(state.directionalEven, retired);
    state.directionalOdd = exportedOdd.Value();
    state.directionalEven = exportedEven.Value();

    for (uint32 level = 0; level < settings.levels && level < 8; ++level) {
        state.directionalWindows[level] = state.clipmap.WindowOrigin(level);
    }

    state.frameDirectionalOdd = odd.Value();
    state.frameDirectionalEven = even.Value();
    return Result<void>::Success();
}

Result<void> RendererGpu::BuildVoxelMaterialBatches(
    const RenderScene& scene, const GpuScene& gpuScene, VoxelConeTracingViewState& state,
    Array<uint32>& indices, Array<InstanceBatch>& batches, Array<uint32>& ranges) noexcept {
    Array<uint32> rows(*allocator_);
    VisibleInstances instances(*allocator_);
    for (const VoxelPageUpdate& update : state.updates) {
        rows.Clear();
        instances.Clear();
        const VoxelBounds page = VoxelPageBounds(state.settings, update.level, update.page);
        const bool dynamicLayer = VoxelBrickDynamic(state.settings, update.brick);
        // opacity와 같은 목록이다(AddVoxelViewPasses). 페이지 밖은 slice 투영이 자른다.
        if (auto appended = state.meshes.AppendPageRows(page, dynamicLayer, rows, instances);
            !appended) {
            return appended;
        }

        const uint32 begin = static_cast<uint32>(batches.Size());
        const bool isFirst = indices.IsEmpty();
        auto appended = AppendInstanceBatches(scene, gpuScene, DrawRows(rows.View(), &instances),
                                              MeshPass::BasePass, renderer_->MaxInstanceIndices(),
                                              *allocator_, indices, batches);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        if (appended.Value() != 0 && !isFirst) {
            // 앞선 페이지들이 목록을 다 썼다. 다음에 다시 만든다. 오래된 페이지가 먼저라 돌아가며
            // 모두 채워진다.
            (dynamicLayer ? state.moving : state.clipmap).MarkPageStale(update.level, update.page);
        } else if (appended.Value() != 0 && !voxelBatchLimitReported_) {
            voxelBatchLimitReported_ = true;
            Log::Warning(LogRenderer,
                         "One voxel page has {Count} more instances than the instance index limit; "
                         "their voxels use gray albedo",
                         appended.Value());
        }

        // 지형 묶음은 메시 뒤에 붙인다(45.2.12절 TNR1d3c — 정적 층만, 그 단계의 voxel LOD 블록).
        const Span<const TerrainVoxelRow> terrainRows =
            dynamicLayer ? Span<const TerrainVoxelRow>() : state.terrain.Rows();
        for (usize row = 0; row < terrainRows.Size(); ++row) {
            const TerrainVoxelRow& terrainRow = terrainRows[row];
            if (!VoxelizesTerrainRow(terrainRow, update.level, page)) {
                continue;
            }

            InstanceBatch batch;
            batch.pass = MeshPass::BasePass;
            batch.cull = graphics::CullMode::None;
            batch.material = terrainRow.materials[update.level];
            batch.count = 1;
            batch.terrainRow = static_cast<uint32>(row);
            batch.terrainLod = terrainRow.lods[update.level];
            batch.terrainLodBlock = renderer_->TerrainVoxelLodBlock(update.level);
            if (auto pushed = batches.TryPushBack(batch); !pushed) {
                return pushed;
            }
        }

        if (!ranges.TryPushBack(begin) ||
            !ranges.TryPushBack(static_cast<uint32>(batches.Size()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

IndirectLightingCaps
RendererGpu::IndirectLightingCapsFor(const graphics::Device& device) const noexcept {
    IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = VoxelConeTracingDeviceSupported(device);
    caps.radiaImplemented = true;
    caps.radiaReflectionsImplemented = true;
    caps.rayTracedGiImplemented = true;
    caps.radiaDevice = DistanceFieldCapsFor(device).radia;
    caps.meshDistanceFields =
        desc_.meshDistanceFieldsCooked && renderer_->DistanceFields().Settings().enabled;
    return caps;
}

RendererGpu::VoxelConeTracingInfo RendererGpu::LatestVoxelConeTracing(RenderSceneId scene,
                                                                      ViewId view) const noexcept {
    VoxelConeTracingInfo info;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const UniquePtr<VoxelConeTracingViewState>& state : buffers->voxelViews) {
            if (state->view == view) {
                info.atlas = state->atlas;
                info.pageTable = state->pageTable;
                for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
                    info.materialAtlases[index] = state->materialAtlases[index];
                }

                info.radianceAtlas = state->radianceAtlas;
                info.directRadianceAtlas = state->directRadianceAtlas;
                info.historyLighting = state->historyLighting;
                info.historySpecular = state->historySpecular;
                info.historyDepth = state->historyDepth;
                info.directionalOdd = state->directionalOdd;
                info.directionalEven = state->directionalEven;
                info.temporalFrame = state->temporalFrame;
                info.injectedLevels = state->injectedLevels;
                info.relightPending = state->relight.Pending();
                info.injectedBricks = state->injectedBricks;

                info.clipmap = &state->clipmap;
                info.updates = state->updates.View();
                info.sectionCount = state->sectionCount;
            }
        }
    }

    return info;
}

} // namespace rocks::render
