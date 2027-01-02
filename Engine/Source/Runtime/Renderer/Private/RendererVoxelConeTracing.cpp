#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "VoxelRowKeys.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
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
#include <Renderer/VoxelClusters.h>
#include <Renderer/VoxelConeTracingGpu.h>
#include <Renderer/VoxelGroupTracker.h>
#include <Renderer/VoxelLightChanges.h>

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

// 행의 층(RenderInstanceMovable이면 동적 — 36.6c절 BW5c)이다.
VoxelLayer VoxelRowLayer(const RenderScene& scene, uint32 row) noexcept {
    return (scene.Flags(row) & RenderInstanceMovable) != 0 ? VoxelLayer::Dynamic
                                                           : VoxelLayer::Static;
}

VoxelBounds VoxelPageBounds(const VoxelConeTracingSettings& settings,
                            const VoxelPageUpdate& update) noexcept {
    const double size = VoxelPageSizeOfLevel(settings, update.level);
    const Vec3d min = Vec3d(static_cast<double>(update.page.x), static_cast<double>(update.page.y),
                            static_cast<double>(update.page.z)) *
                      size;
    return VoxelBounds{min, min + Vec3d(size, size, size)};
}

// 지형 행을 페이지 update에 voxel로 넣는가다(45.2.12절 TNR1d3c).
bool VoxelizesTerrainRow(const TerrainVoxelRow& row, const VoxelConeTracingSettings& settings,
                         const VoxelPageUpdate& update) noexcept {
    return update.layer == VoxelLayer::Static && (row.levels & (1u << update.level)) != 0 &&
           OverlapsVoxelBounds(row.bounds, VoxelPageBounds(settings, update));
}

// 낱개로 voxel화하는 행인가(간접 조명에 기여하는 정적 메시이며 depth pass 항목이 있다)다.
// skinned 메시는 opacity CS가 skinning 전 위치를 읽고 재질 pass가 거르므로 넣지 않는다(36.7.1절
// VC8a). 인스턴스 묶음은 VoxelGroupTracker가 맡는다.
bool IsVoxelizedRow(const RenderScene& scene, uint32 row) noexcept {
    return HasVoxelizedItems(scene, row) && scene.Kind(row) == RenderInstanceKind::StaticMesh;
}

// row에서 그릴 인스턴스마다 visit(인스턴스)를 부른다. 묶음이면 visible이 고른 자리이고(점유한
// 것만), 다른 행은 하나다.
template <typename Visit>
void ForEachVoxelInstance(const RenderScene& scene, const VisibleInstances& visible, uint32 row,
                          Visit&& visit) noexcept {
    const RenderInstanceGroup* group = scene.InstanceGroup(row);
    if (group == nullptr) {
        visit(VoxelBatchInstance{row});
        return;
    }

    ForEachDrawnChunk(*group, &visible, row, [&](uint32 chunk, uint32, uint64 slots) noexcept {
        for (uint64 bits = group->OccupiedMask(chunk) & slots; bits != 0; bits &= bits - 1) {
            visit(VoxelBatchInstance{
                row, chunk * InstanceChunkSlots +
                         static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(bits))});
        }
    });
}

// 페이지에 닿는 메시를 모은다: 낱개 행은 clipmap의 목록, 묶음은 상자가 닿는 자리다. rows와
// instances를 먼저 비운다. rows는 오름차순이다. 오류: 할당 실패.
Result<void> CollectVoxelPageRows(const VoxelClipmap& clipmap, const VoxelGroupTracker& groups,
                                  const VoxelPageUpdate& update, Array<uint32>& rows,
                                  VisibleInstances& instances) noexcept {
    rows.Clear();
    instances.Clear();
    bool listed = true;
    clipmap.EachRow(update,
                    [&](uint32 row) noexcept { listed = listed && rows.TryPushBack(row).IsOk(); });
    if (!listed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!clipmap.InGroupPages(update)) {
        return Result<void>::Success();
    }

    if (auto appended = groups.AppendPageRows(VoxelPageBounds(clipmap.Settings(), update),
                                              update.layer == VoxelLayer::Dynamic, rows, instances);
        !appended) {
        return appended;
    }

    // 낱개 행과 묶음 행이 섞이는 순서를 맞춘다(AppendInstanceBatches가 오름차순을 받는다).
    rows.Sort();
    return Result<void>::Success();
}

// rows의 후보 번호(27.4절 — CandidatesOfRow) 순으로 인스턴스를 붙인다. 묶음은 그리는 chunk의 점유한
// 자리 모두가 번호를 갖는다. 오류: 할당 실패.
Result<void> AppendCandidateInstances(const RenderScene& scene, const DrawRows& rows,
                                      Array<VoxelBatchInstance>& out) noexcept {
    bool listed = true;
    for (const uint32 row : rows.rows) {
        const RenderInstanceGroup* group = scene.InstanceGroup(row);
        if (group == nullptr) {
            listed = listed && out.TryPushBack(VoxelBatchInstance{row}).IsOk();
            continue;
        }

        ForEachDrawnChunk(*group, rows.instances, row, [&](uint32 chunk, uint32, uint64) noexcept {
            for (uint64 bits = group->OccupiedMask(chunk); bits != 0; bits &= bits - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots +
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(bits));
                listed = listed && out.TryPushBack(VoxelBatchInstance{row, slot}).IsOk();
            }
        });
    }

    return listed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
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

VoxelBounds VoxelRowBounds(const RenderScene& scene, uint32 row) noexcept {
    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    return VoxelBounds{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
}

// 묶음을 고를 수 없는 메시가 slice 타일마다 그려지는 횟수(축 셋 × slice 16)다.
constexpr uint64 VoxelWholeMeshSlices = VoxelMaterialAxisCount * VoxelBrickSize;

// 한 행이 페이지에 이보다 많은 인스턴스를 그리면 삼각형 묶음을 고르지 않고 메시 전체를 함께 그린다.
// 메시가 많으면 하나하나는 작아 고를 것이 적고, 고르는 비용만 인스턴스 수만큼 든다.
constexpr usize VoxelClusterInstanceLimit = 64;

// VoxelClipmap::TakeUpdates가 페이지 비용을 잴 때 읽는 장면이다.
struct VoxelMeasureContext {
    const RenderScene& scene;
    const RenderMeshTable& meshes;
    const VoxelConeTracingSettings& settings;
    const VoxelClipmap& clipmap;
    Span<const TerrainVoxelRow> terrain;
    const VoxelGroupTracker& groups;
    Array<uint32>& rows;
    VisibleInstances& instances;
    Array<VoxelClusterHit>& hits;
    Array<TerrainVoxelPatch>& patches;
};

// 지형 행이 페이지 update에 넣는 조각을 out 뒤에 붙인다(45.2.12절 TNR1d3c). 그 단계에 들지 않는
// 행은 붙이지 않는다. origin은 brick의 atlas 원점이다. 오류: 할당 실패.
Result<void> AppendTerrainPagePatches(const RenderTerrainTable& terrains,
                                      Span<const TerrainVoxelRow> rows, uint32 row,
                                      const VoxelConeTracingSettings& settings,
                                      const VoxelPageUpdate& update, const IntVec3& origin,
                                      Array<TerrainVoxelPatch>& out) noexcept {
    if (row >= rows.Size() || !VoxelizesTerrainRow(rows[row], settings, update)) {
        return Result<void>::Success();
    }

    return AppendTerrainVoxelPatches(terrains.Desc(row), rows[row].lods[update.level], settings,
                                     update.level, update.page, origin, out);
}

// 지형이 페이지에 그리는 비용이다. 지형은 slice마다 component 전체를 그리지만, 페이지끼리 비교할
// 값이라 겹친 칸의 삼각형만 센다. 할당에 실패하면 표면이 있다고 본다.
uint64 MeasureTerrainPage(VoxelMeasureContext& context, const VoxelPageUpdate& page) noexcept {
    if (!context.clipmap.InWindowPages(page)) {
        return 0;
    }

    context.patches.Clear();
    for (uint32 row = 0; row < context.terrain.Size(); ++row) {
        if (!AppendTerrainPagePatches(context.scene.Terrains(), context.terrain, row,
                                      context.settings, page, IntVec3(0, 0, 0), context.patches)) {
            return VoxelWholeMeshSlices;
        }
    }

    uint64 quads = 0;
    for (const TerrainVoxelPatch& patch : context.patches) {
        quads += static_cast<uint64>(patch.quadCount.x) * static_cast<uint64>(patch.quadCount.y);
    }

    return quads * 2u * VoxelWholeMeshSlices;
}

// row에서 페이지에 그리는 인스턴스 수다(limit까지만 센다).
usize CountVoxelInstances(const RenderScene& scene, const VisibleInstances& visible, uint32 row,
                          usize limit) noexcept {
    usize count = 0;
    if (const RenderInstanceGroup* group = scene.InstanceGroup(row); group != nullptr) {
        ForEachDrawnChunk(*group, &visible, row, [&](uint32 chunk, uint32, uint64 slots) noexcept {
            count += platform::PlatformMath::PopCount64(group->OccupiedMask(chunk) & slots);
        });
        return math::Min(count, limit);
    }

    return 1;
}

// 인스턴스 하나가 페이지에 그리는 비용(재질 slice에 그리는 삼각형 수)이다. 겹치는 묶음이 없으면
// 0이다. picksClusters가 거짓이면 삼각형 묶음을 고르지 않고 상자만 본다.
uint64 MeasureVoxelInstance(VoxelMeasureContext& context, const VoxelPageUpdate& page,
                            const RenderMesh& mesh, const VoxelBatchInstance& instance,
                            bool picksClusters) noexcept {
    const VoxelLocalToVoxel localToVoxel =
        ComputeVoxelLocalToVoxel(context.settings, page.level, page.page,
                                 VoxelInstanceLocalToWorld(context.scene, instance));
    const auto slicesOf = [](const VoxelSliceRange& range) noexcept {
        uint64 slices = 0;
        for (uint32 axis = 0; axis < VoxelMaterialAxisCount; ++axis) {
            slices += range.last[axis] - range.first[axis] + 1u;
        }

        return slices;
    };
    const double padding = VoxelClusterPadding(context.scene, instance.row,
                                               VoxelSizeOfLevel(context.settings, page.level));
    uint64 wholeSlices = VoxelWholeMeshSlices;
    if (!picksClusters) {
        VoxelSliceRange range;
        const Vec3d center = mesh.bounds.center;
        const Vec3d extent = mesh.bounds.extent;
        if (!FindVoxelSlices(localToVoxel, center - extent, center + extent, range,
                             math::Max(padding, 0.0))) {
            return 0;
        }

        wholeSlices = slicesOf(range);
    }

    uint64 cost = 0;
    uint32 lastSection = NumericLimits<uint32>::Max();
    for (const DrawItemKey& item : context.scene.IndirectDrawItems(instance.row)) {
        if (!IsVoxelizedPass(item.pass) || item.section == lastSection ||
            item.section >= mesh.sections.Size()) {
            continue;
        }

        lastSection = item.section;
        const uint64 triangles = mesh.sections[item.section].indexCount / 3;
        // 묶음이 없거나 목록을 할당하지 못하면 전체로 본다.
        if (!picksClusters || mesh.clusters.IsEmpty() ||
            !FindVoxelClusters(mesh, item.section, localToVoxel, context.hits)) {
            cost += triangles * wholeSlices;
            continue;
        }

        // opacity는 옮기기 전 위치로 만들므로, 그 위치가 겹치지 않으면 재질도 쓸 곳이 없다.
        if (context.hits.IsEmpty()) {
            continue;
        }

        if (padding < 0.0 || (padding > 0.0 && !FindVoxelClusters(mesh, item.section, localToVoxel,
                                                                  context.hits, padding))) {
            cost += triangles * wholeSlices;
            continue;
        }

        for (const VoxelClusterHit& hit : context.hits) {
            cost += slicesOf(hit.slices) * RenderMeshClusterTriangles;
        }
    }

    return cost;
}

// 페이지를 만드는 비용이다. 겹치는 표면이 없으면 0이다.
uint64 MeasureVoxelPage(void* user, const VoxelPageUpdate& page) noexcept {
    VoxelMeasureContext& context = *static_cast<VoxelMeasureContext*>(user);
    uint64 cost = MeasureTerrainPage(context, page);
    if (!CollectVoxelPageRows(context.clipmap, context.groups, page, context.rows,
                              context.instances)) {
        // 목록을 할당하지 못하면 표면이 있다고 본다.
        return cost + VoxelWholeMeshSlices;
    }

    for (const uint32 row : context.rows) {
        const RenderMesh* mesh = context.meshes.Find(context.scene.IndirectMesh(row));
        if (mesh == nullptr) {
            continue;
        }

        const bool picksClusters =
            CountVoxelInstances(context.scene, context.instances, row,
                                VoxelClusterInstanceLimit + 1) <= VoxelClusterInstanceLimit;
        ForEachVoxelInstance(context.scene, context.instances, row,
                             [&](const VoxelBatchInstance& instance) noexcept {
                                 cost += MeasureVoxelInstance(context, page, *mesh, instance,
                                                              picksClusters);
                             });
    }

    return cost;
}

// opacity CS로 한 번에 넘기는 구간 사이의 빈 묶음 수 상한이다. CS가 겹치지 않는 삼각형을 바로
// 버리므로 짧은 틈은 dispatch를 나누지 않고 함께 넘긴다.
constexpr uint32 VoxelizeRunGap = 3;

// section의 페이지와 겹치는 묶음을 이어진 구간마다 하나씩 out에 붙인다(36.7.2절 VC8b). 묶음이 없는
// 메시와, localToVoxel이 null인 것(여러 인스턴스를 함께 그린다)은 section 전체다.
Result<void> AppendVoxelizeRuns(const RenderMesh& mesh, uint32 sectionIndex,
                                const RenderMeshSection& range,
                                const VoxelLocalToVoxel* localToVoxel, VoxelizeSection section,
                                Array<VoxelClusterHit>& hits,
                                Array<VoxelizeSection>& out) noexcept {
    const uint32 triangles = range.indexCount / 3;
    if (mesh.clusters.IsEmpty() || localToVoxel == nullptr) {
        section.firstIndex = range.firstIndex;
        section.triangleCount = triangles;
        return out.TryPushBack(section);
    }

    if (auto found = FindVoxelClusters(mesh, sectionIndex, *localToVoxel, hits); !found) {
        return found;
    }

    for (usize index = 0; index < hits.Size();) {
        const uint32 first = hits[index].cluster;
        uint32 last = first;
        for (++index; index < hits.Size() && hits[index].cluster <= last + 1 + VoxelizeRunGap;
             ++index) {
            last = hits[index].cluster;
        }

        const uint32 begin = first * RenderMeshClusterTriangles;
        section.firstIndex = range.firstIndex + begin * 3;
        section.triangleCount =
            math::Min((last + 1) * RenderMeshClusterTriangles, triangles) - begin;
        if (auto pushed = out.TryPushBack(section); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 인스턴스들(section.firstInstance부터 section.instanceCount개)이 함께 그리는 section을 붙인다.
// localToVoxel은 인스턴스가 하나일 때 그 행렬이다(null이면 삼각형 묶음을 고르지 않는다). 항목은
// section 순이다(같은 section의 depth 항목은 하나만 쓴다).
Result<void> AppendVoxelizeSections(Span<const DrawItemKey> items, const RenderMesh& mesh,
                                    const VoxelLocalToVoxel* localToVoxel,
                                    const VoxelizeSection& section, Array<VoxelClusterHit>& hits,
                                    Array<VoxelizeSection>& out) noexcept {
    uint32 lastSection = NumericLimits<uint32>::Max();
    for (const DrawItemKey& item : items) {
        if (!IsVoxelizedPass(item.pass) || item.section == lastSection ||
            item.section >= mesh.sections.Size() || mesh.sections[item.section].indexCount == 0) {
            continue;
        }

        lastSection = item.section;
        if (auto appended = AppendVoxelizeRuns(mesh, item.section, mesh.sections[item.section],
                                               localToVoxel, section, hits, out);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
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

void RetireVoxelRadiance(VoxelConeTracingViewState& state, Array<RenderHandle>& retired) noexcept {
    for (RenderHandle& radiance : state.radianceAtlases) {
        RetireVoxelHandle(radiance, retired);
    }

    state.radianceStages = 0;
}

} // namespace

bool MakeVoxelRowPose(const RenderScene& scene, uint32 row, const RenderMaterialTable* materials,
                      VoxelRowPose& pose) noexcept {
    if (row >= scene.RowCount() || !IsVoxelizedRow(scene, row)) {
        return false;
    }

    pose.localToWorld = scene.LocalToWorld(row);
    pose.bounds = VoxelRowBounds(scene, row);
    pose.mesh = scene.IndirectMesh(row);
    pose.indirectStamp = scene.IndirectStamp(row);
    const VoxelRowKeys keys = MakeVoxelRowKeys(scene, row, materials);
    pose.sectionKey = keys.sectionKey;
    pose.materialKey = keys.materialKey;
    pose.layer = VoxelRowLayer(scene, row);
    return true;
}

void RendererGpu::ReleaseVoxelViews(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<VoxelConeTracingViewState>& state : buffers.voxelViews) {
        RetireVoxelHandle(state->atlas, retired);
        RetireVoxelHandle(state->pageTable, retired);
        for (RenderHandle& material : state->materialAtlases) {
            RetireVoxelHandle(material, retired);
        }

        RetireVoxelRadiance(*state, retired);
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

        RetireVoxelRadiance(state, retired);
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

        // 재질 voxel화(36.4b절 VC4a)는 머티리얼 집합과 모으기 셰이더가 있고 radiance를 쓰는 모드일
        // 때다(모드 0은 opacity만 읽는다 — 36.7.1절 VC8a). 한 프레임 갱신 수는 slice 대상
        // 높이(갱신마다 타일 행 셋 × 16)가 장치 2D 한도 안이어야 한다.
        const uint32 materialUpdateLimit =
            voxelGatherOpen_ && project_ != nullptr && settings.integrationMode != 0
                ? device.Caps().limits.textureSize2D /
                      (VoxelSliceTileSize * VoxelSliceRowsPerUpdate)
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
    // 처음이거나 배치가 바뀌거나 장치 자원이 끊기면 clipmap을 다시 설정한다(점유 페이지가 모두
    // dirty가 된다). 재질 atlas가 있는가가 지금 재질 voxel화와 다르면(머티리얼 집합이 붙거나
    // 떨어짐) 다시 설정한다. brick이 하나도 없어 atlas를 아직 만들지 않은 것은 다시 설정할 까닭이
    // 아니다 (비었다고 확인한 페이지를 잊으면 프레임마다 같은 페이지만 잰다).
    bool reset = state.incomplete || !SameVoxelClipmapLayout(state.settings, settings) ||
                 state.clipmap.PageTableTexelCount() == 0;
    if (state.atlas.IsNull()) {
        reset = reset || state.clipmap.FreeBrickCount() != VoxelBrickCapacity(settings);
    } else {
        reset = reset || state.materialAtlases[0].IsNull() == materialVoxels;
        auto atlasState = handles.State(state.atlas);
        reset = reset || !atlasState || atlasState.Value() != RenderResourceState::Ready;
        for (const RenderHandle material : state.materialAtlases) {
            if (!reset && !material.IsNull()) {
                auto materialState = handles.State(material);
                reset = !materialState || materialState.Value() != RenderResourceState::Ready;
            }
        }
    }

    // 새 atlas를 만들 차례인가다. 새 atlas 내용은 voxel화 전에 읽히지 않는다.
    const bool rebuild = reset || state.atlas.IsNull();

    // 옛 handle(atlas·페이지 표·재질 셋)을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다.
    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 2 + VoxelMaterialAtlasCount +
                                                  VoxelMaxBounces);
        !reserved) {
        return reserved;
    }

    // 아래 어디서든 실패하면 고른 페이지를 만들지 못했을 수 있다. 끝까지 가야 내린다.
    state.incomplete = true;
    if (reset) {
        if (auto configured = state.clipmap.Configure(settings); !configured) {
            return configured;
        }

        if (auto configured = state.groups.Configure(settings); !configured) {
            return configured;
        }

        state.rows.Reset();
        state.motion.Reset();
        state.terrain.Clear();
        state.waitingRows.Clear();
    }

    // 주입 결과를 이어 쓸 수 있는가(43.5a절 BW1 — 주입 셰이더가 읽는 설정이 같을 때)다. 전파 수가
    // 바뀐 것은 AddVoxelInjection이 atlas 수로 가린다.
    if (rebuild || platform::AtomicLoad(&voxelInjectBindFailures_) != 0 ||
        settings.injectionMultiplier != state.settings.injectionMultiplier ||
        settings.emissiveMultiplier != state.settings.emissiveMultiplier ||
        settings.coneMaxLength != state.settings.coneMaxLength ||
        settings.relightBudget != state.settings.relightBudget) {
        state.validRadianceLevels = 0;
    } else if (state.validRadianceLevels != 0) {
        for (uint32 stage = 0; stage < state.radianceStages; ++stage) {
            const auto status = handles.State(state.radianceAtlases[stage]);
            if (!status || status.Value() != RenderResourceState::Ready) {
                state.validRadianceLevels = 0;
            }
        }
    }

    // 주입하지 않는 모드(0)이거나 새로 만들면 옛 radiance를 놓는다.
    if (rebuild || !materialVoxels) {
        RetireVoxelRadiance(state, retired);
    }

    state.settings = settings;

    // 행 경계를 모아 점유와 페이지마다의 행 목록을 정한다.
    const uint32 rowCount = scene.RowCount();
    const RenderMeshTable& meshes = renderer_->Meshes();
    const uint32 pagesPerFrame = materialVoxels
                                     ? math::Min(settings.brickUpdatesPerFrame, materialUpdateLimit)
                                     : settings.brickUpdatesPerFrame;
    state.occupants.Clear();
    state.excludedGroups.Clear();
    for (uint32 row = 0; row < rowCount; ++row) {
        const bool isGroup = VoxelGroupTracker::IsVoxelizedGroup(scene, row);
        if (!isGroup && !IsVoxelizedRow(scene, row)) {
            state.motion.Forget(row);
            continue;
        }

        const VoxelBounds bounds = VoxelRowBounds(scene, row);
        // 처음 보는 행은 재지 않는다: 장면을 처음 볼 때는 모든 행이 dirty다.
        if (state.motion.IsFollowed(row) ||
            ((isGroup ? state.groups.IsTracked(row) : state.rows.IsTracked(row)) &&
             scene.DirtyFrame(row) > state.seenSceneFrame)) {
            const RenderMesh* const mesh = meshes.Find(scene.IndirectMesh(row));
            const RenderLocalBounds local = isGroup ? scene.InstanceGroup(row)->LocalBounds()
                                            : mesh != nullptr ? mesh->bounds
                                                              : RenderLocalBounds{};
            auto slow = state.motion.Follow(
                row, scene.Generation(row), scene.LocalToWorld(row), local,
                VoxelRowRefreshFrames(state.clipmap.PageCount(bounds), pagesPerFrame),
                settings.minVoxelSize);
            if (!slow) {
                return Result<void>::Failure(slow.Error());
            }

            if (!slow.Value()) {
                if (isGroup) {
                    if (auto pushed = state.excludedGroups.TryPushBack(row); !pushed) {
                        return pushed;
                    }
                }

                continue;
            }
        }

        if (isGroup) {
            continue;
        }

        if (auto pushed =
                state.occupants.TryPushBack(VoxelOccupant{bounds, row, VoxelRowLayer(scene, row)});
            !pushed) {
            return pushed;
        }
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

    // 묶음은 인스턴스마다 닿는 페이지를 점유한다(55.5절 RSI3a).
    const RenderMaterialTable* materialTable = materialVoxels ? &renderer_->Materials() : nullptr;
    if (auto updated =
            state.groups.Update(scene, camera, materialTable, state.excludedGroups.View());
        !updated) {
        return updated;
    }

    if (auto updated = state.clipmap.Update(camera, state.occupants.View(), state.terrain.Pages(),
                                            state.groups.Pages(false), state.groups.Pages(true));
        !updated) {
        return updated;
    }

    // 기다리던 GPU 행을 받은 행은 재질 voxel을 한 번 더 만든다.
    for (usize index = 0; index < state.waitingRows.Size();) {
        const VoxelConeTracingViewState::WaitingRow waiting = state.waitingRows[index];
        const bool isAlive = waiting.row < rowCount && scene.IsRowAlive(waiting.row) &&
                             scene.Generation(waiting.row) == waiting.generation;
        if (isAlive && !gpuScene.HasAllRows(scene, waiting.row)) {
            ++index;
            continue;
        }

        if (isAlive && scene.InstanceGroup(waiting.row) != nullptr) {
            state.groups.MarkRowStale(waiting.row);
        } else if (isAlive) {
            const VoxelBounds bounds = VoxelRowBounds(scene, waiting.row);
            for (uint32 level = 0; level < settings.levels; ++level) {
                state.clipmap.MarkDirty(VoxelRowLayer(scene, waiting.row), level, bounds.min,
                                        bounds.max);
            }
        }

        state.waitingRows[index] = state.waitingRows.Last();
        (void)state.waitingRows.TryPopBack();
    }

    state.clipmap.MarkPages(VoxelLayer::Static, state.groups.Marks(false));
    state.clipmap.MarkPages(VoxelLayer::Dynamic, state.groups.Marks(true));

    // 바뀐 행(추가·이동·삭제·머티리얼)의 옛·새 상자를 dirty로 둔다. 움직임은 단계마다 문턱을 넘을
    // 때만이다(36.7.3절 VC8c).
    state.rows.BeginFrame();
    // 재질을 voxel화하지 않아도 본다: 셰이더 컴파일이 끝나면 그 section이 opacity에 들어온다.
    // 장면의 컬렉션 값이 바뀐 것도 머티리얼이 바뀐 것이다.
    const bool materialsChanged =
        renderer_->Materials().Revision() != state.seenMaterialRevision ||
        scene.ParameterCollections().Revision() != state.seenCollectionRevision;
    state.seenCollectionRevision = scene.ParameterCollections().Revision();
    state.seenMaterialRevision = renderer_->Materials().Revision();
    const uint32 trackedCount = math::Max(rowCount, state.rows.RowCount());
    usize occupant = 0;
    for (uint32 row = 0; row < trackedCount; ++row) {
        const bool now = occupant < state.occupants.Size() && state.occupants[occupant].row == row;
        if (!now) {
            if (auto tracked = state.rows.Track(row, nullptr, state.clipmap); !tracked) {
                return tracked;
            }

            continue;
        }

        ++occupant;
        if (!state.rows.NeedsTrack(scene, row, state.seenSceneFrame, materialsChanged)) {
            continue;
        }

        VoxelRowPose pose;
        (void)MakeVoxelRowPose(scene, row, materialTable, pose);
        if (const RenderMesh* mesh = meshes.Find(pose.mesh); mesh != nullptr) {
            FillVoxelRowMesh(scene, row, *mesh, pose);
        }

        if (auto tracked = state.rows.Track(row, &pose, state.clipmap); !tracked) {
            return tracked;
        }
    }

    for (const TerrainVoxelChange& change : state.terrain.Changes()) {
        // 머티리얼 값만 바뀐 페이지도 dirty로 둔다. 프레임마다 바뀌어도 아직 만들지 않은 페이지가
        // 예산의 절반을 먼저 쓰고, 나머지는 기다린 시간 순이라 굶는 페이지가 없다(36.7.3절).
        for (uint32 level = 0; level < settings.levels; ++level) {
            if (((change.dirtyLevels | change.staleLevels) & (1u << level)) != 0) {
                state.clipmap.MarkDirty(VoxelLayer::Static, level, change.bounds.min,
                                        change.bounds.max);
            }
        }

        state.terrainShadowChanged = state.terrainShadowChanged || change.dirtyLevels != 0;
    }

    state.seenSceneFrame = scene.LastFrame();
    VoxelUpdateBudget budget;
    budget.pages = pagesPerFrame;
    VoxelMeasureContext measure{scene,
                                meshes,
                                settings,
                                state.clipmap,
                                state.terrain.Rows(),
                                state.groups,
                                state.pageRows,
                                state.pageInstances,
                                state.clusterHits,
                                state.terrainPatches};
    if (auto taken = state.clipmap.TakeUpdates(budget, &MeasureVoxelPage, &measure, state.updates);
        !taken) {
        return taken;
    }

    // 직접광의 가시성 광선은 창을 벗어나면 더 넓은 단계를 읽는다(36.6a절 BW5a). 다른 페이지의
    // 그림자까지 바뀔 수 있어 갱신한 단계와 그보다 세밀한 단계 전체를 무효화한다. 다중 반사는
    // 단계 사이를 추적한다.
    uint32 changedLevels = state.clipmap.ChangedLevels();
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
    for (const VoxelPageUpdate& update : state.updates) {
        const IntVec3 origin = VoxelBrickOrigin(settings, update.brick);
        if (auto pushed = state.origins.TryPushBack(origin); !pushed) {
            return pushed;
        }

        // 갱신 페이지와 겹친 그 층의 행만 그린다(36.6c절 BW5c).
        if (auto collected = CollectVoxelPageRows(state.clipmap, state.groups, update,
                                                  state.pageRows, state.pageInstances);
            !collected) {
            return collected;
        }

        // 지형은 늘 정적 층이다(45.2.12절 TNR1d3c).
        for (usize row = 0;
             state.clipmap.InWindowPages(update) && row < state.terrain.Rows().Size(); ++row) {
            state.terrainPatches.Clear();
            const TerrainVoxelRow& terrainRow = state.terrain.Rows()[row];
            if (auto appended = AppendTerrainPagePatches(terrains, state.terrain.Rows(),
                                                         static_cast<uint32>(row), settings, update,
                                                         origin, state.terrainPatches);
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

        bool pending = false;
        for (const uint32 row : state.pageRows) {
            // GPU 행을 기다리는 인스턴스는 재질 voxel에서 빠진다(opacity는 GPU 행을 읽지 않는다).
            // 행을 받은 프레임에 다시 만들도록 적어 둔다.
            if (materialVoxels && !gpuScene.HasAllRows(scene, row)) {
                if (auto noted = NoteWaitingVoxelRow(state, row, scene.Generation(row)); !noted) {
                    return noted;
                }
            }

            const RenderMeshId meshId = scene.IndirectMesh(row);
            const RenderMesh* mesh = meshes.Find(meshId);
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
                               meshId.slot.index, meshId.slot.generation);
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
            // 인스턴스가 적으면 하나씩 겹치는 삼각형 묶음만, 많으면 메시 전체를 한 번에 넘긴다.
            const bool picksClusters =
                !mesh->clusters.IsEmpty() &&
                CountVoxelInstances(scene, state.pageInstances, row,
                                    VoxelClusterInstanceLimit + 1) <= VoxelClusterInstanceLimit;
            Result<void> placed = Result<void>::Success();
            ForEachVoxelInstance(
                scene, state.pageInstances, row, [&](const VoxelBatchInstance& instance) noexcept {
                    if (!placed) {
                        return;
                    }

                    const VoxelLocalToVoxel localToVoxel =
                        ComputeVoxelLocalToVoxel(settings, update.level, update.page,
                                                 VoxelInstanceLocalToWorld(scene, instance));
                    placed = state.instances.TryPushBack(MakeVoxelizeInstance(localToVoxel));
                    if (!placed || !picksClusters) {
                        return;
                    }

                    section.firstInstance = static_cast<uint32>(state.instances.Size() - 1);
                    section.instanceCount = 1;
                    placed =
                        AppendVoxelizeSections(scene.IndirectDrawItems(row), *mesh, &localToVoxel,
                                               section, state.clusterHits, state.sections);
                });
            if (!placed) {
                return placed;
            }

            if (!picksClusters) {
                section.instanceCount =
                    static_cast<uint32>(state.instances.Size()) - section.firstInstance;
                if (auto appended =
                        AppendVoxelizeSections(scene.IndirectDrawItems(row), *mesh, nullptr,
                                               section, state.clusterHits, state.sections);
                    !appended) {
                    return appended;
                }
            }
        }

        if (pending) {
            state.clipmap.MarkPageDirty(update);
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

    (void)state.clipmap.FillPageTable(table.Value());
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
    GraphTexture gbufferA, GraphTexture gbufferB, GraphTexture velocity, GraphTexture white,
    GraphTexture& screen, GraphTexture& irradiance, GraphTexture& specular,
    GraphTexture& translucencyVolume, Array<RenderHandle>& retired) noexcept {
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
    inputs.halfResolution =
        state->settings.halfResolution && voxelAmbientOcclusion_.upsampleEntry != NoShaderSetEntry;
    // 지난 그래프가 실패했으면 history에 장치 자원이 없다(CanImport).
    const bool continues = temporalOn && graph.CanImport(state->historyLighting) &&
                           graph.CanImport(state->historySpecular) &&
                           graph.CanImport(state->historyDepth) && !view.historyReset &&
                           state->historyFrame + 1 == state->seenSceneFrame &&
                           state->historyExtent == view.view.bufferSize &&
                           state->historyRectMin == view.view.viewRectMin &&
                           state->historyRectSize == view.view.renderSize &&
                           state->historyMode == state->settings.integrationMode &&
                           state->historyHalf == inputs.halfResolution;
    const uint32 temporalFrame = continues ? state->temporalFrame + 1 : 0u;
    inputs.rotation = temporalOn ? VoxelTemporalRotation(temporalFrame) : 0.0;
    inputs.traceJitter = VoxelHalfTraceJitter(temporalOn ? temporalFrame : 0u);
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
        inputs.velocity = velocity;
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
        auto lighting = graph.ExportTexture(output.Value().historyLighting);
        auto historySpecular = graph.ExportTexture(output.Value().historySpecular);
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
        state->historyHalf = inputs.halfResolution;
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
    // radiance atlas 수다(직접광 하나 + 전파 bounces − 1번 — 36.4c절 VC5).
    const bool propagate = settings.bounces >= 2 && voxelInject_.bounceEntry != NoShaderSetEntry;
    if (settings.bounces >= 2 && !propagate && !voxelBounceMissingReported_) {
        voxelBounceMissingReported_ = true;
        Log::Error(LogRenderer, "Voxel cone tracing bounces need the voxel bounce shader (an old "
                                "cook); voxel radiance is drawn without bounces");
    }

    const uint32 stages = propagate ? settings.bounces : 1u;
    if (stages != state.radianceStages) {
        state.validRadianceLevels = 0;
    }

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
    Array<uint32> lightRows(*allocator_);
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
        if (auto pushed = lights.TryPushBack(light); !pushed) {
            return pushed;
        }

        if (auto pushed = lightRows.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    // 바뀐 광원이 닿는 brick만 다시 주입한다(36.7.7절). directional이 바뀌면 전부다.
    VoxelLightChanges lightChanges(*allocator_);
    if (state.validRadianceLevels != 0) {
        if (auto collected =
                lightChanges.Collect(state.injectedLights.View(), state.injectedLightRows.View(),
                                     lights.View(), lightRows.View());
            !collected) {
            return collected;
        }
    }

    const uint32 allLevels = (1u << settings.levels) - 1u;
    if (lightChanges.Everywhere()) {
        // 예산이 있으면 옛 빛을 두고 나눠 다시 주입한다.
        if (settings.relightBudget != 0) {
            state.relightLevels |= state.validRadianceLevels;
        } else {
            state.validRadianceLevels = 0;
        }
    }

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

    // 전파는 이웃 brick의 앞 단계 값을 읽으므로 무엇이든 바뀌면 모든 brick에 미친다. 예산이 있으면
    // 모두 대기 표에 넣고, 표가 빌 때마다 남은 전파 수만큼 되풀이해 같은 결과로 모인다.
    if (stages > 1 && state.validRadianceLevels != 0) {
        const bool changed = state.validRadianceLevels != allLevels || state.relightLevels != 0 ||
                             !lightChanges.IsEmpty() || !state.updates.IsEmpty();
        if (settings.relightBudget == 0) {
            state.validRadianceLevels = changed ? 0u : state.validRadianceLevels;
        } else if (changed) {
            state.relightLevels = allLevels;
            state.relightRounds = stages - 1;
        } else if (state.relight.Pending() == 0 && state.relightRounds != 0) {
            state.relightLevels = allLevels;
            --state.relightRounds;
        }
    }

    state.injectedBricks = 0;
    GraphTexture radiance[VoxelMaxBounces] = {};
    if (state.validRadianceLevels != 0) {
        for (uint32 stage = 0; stage < stages; ++stage) {
            auto previous =
                graph.ImportTexture(state.radianceAtlases[stage],
                                    stage == 0 ? "VoxelRadianceAtlas" : "VoxelBounceRadiance");
            if (!previous) {
                return Result<void>::Failure(previous.Error());
            }

            radiance[stage] = previous.Value();
        }

        state.frameRadiance = radiance[stages - 1];
        if (state.validRadianceLevels == allLevels && state.relightLevels == 0 &&
            state.relight.Pending() == 0 && lightChanges.IsEmpty()) {
            state.injectedLights = Move(lights);
            state.injectedLightRows = Move(lightRows);
            return Result<void>::Success();
        }
    }

    // 시간 분할 재조명(36.6b절 BW5b)은 직전 radiance를 이어 쓸 때만이다. 아니면 대기 표를 비우고
    // 단계 전체를 주입한다.
    const bool incremental = settings.relightBudget != 0 && !state.frameRadiance.IsNull();
    if (!incremental) {
        state.relight.Clear();
        state.relightLevels = 0;
        state.relightRounds = 0;
    } else if (state.relight.Capacity() != VoxelBrickCapacity(settings)) {
        if (auto reset = state.relight.Reset(VoxelBrickCapacity(settings)); !reset) {
            return reset;
        }
    }

    Array<VoxelInjectBrick> bricks(*allocator_);
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    const auto lightChanged = [&](uint32 level, const IntVec3& page) noexcept {
        const double pageSize = VoxelPageSizeOfLevel(settings, level);
        const Vec3d min(page.x * pageSize, page.y * pageSize, page.z * pageSize);
        return lightChanges.Touches(min, min + Vec3d(pageSize, pageSize, pageSize));
    };
    for (uint32 level = 0; level < settings.levels; ++level) {
        const bool valid = (state.validRadianceLevels & (1u << level)) != 0;
        const bool relight = incremental && (state.relightLevels & (1u << level)) != 0;
        if (valid && !relight && lightChanges.IsEmpty()) {
            continue;
        }

        const IntVec3 origin = state.clipmap.WindowOrigin(level);
        for (int32 z = 0; z < pages; ++z) {
            for (int32 y = 0; y < pages; ++y) {
                for (int32 x = 0; x < pages; ++x) {
                    const IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    // 바뀐 광원이 닿는 brick은 예산이 있으면 대기 표로, 없으면 바로 주입한다.
                    const bool now = !valid || (!incremental && lightChanged(level, page));
                    if (!now && !relight && !lightChanged(level, page)) {
                        continue;
                    }

                    // 두 층의 점유 brick이다(36.6c절 BW5c).
                    for (const VoxelLayer layer : {VoxelLayer::Static, VoxelLayer::Dynamic}) {
                        const uint32 brick = state.clipmap.BrickOf(layer, level, page);
                        if (brick == VoxelNoBrick) {
                            continue;
                        }

                        if (!now) {
                            (void)state.relight.Enqueue(VoxelPageUpdate{level, page, brick, layer});
                            continue;
                        }

                        state.relight.Remove(brick);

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
            // 단계 전체를 주입하면 위에서 이미 넣었다.
            if ((state.validRadianceLevels & (1u << update.level)) == 0) {
                continue;
            }

            if (auto pushed =
                    bricks.TryPushBack(VoxelInjectBrick{update.level, update.page, update.brick});
                !pushed) {
                return pushed;
            }
        }

        // 나머지는 순환 cursor로 예산만큼 다시 주입한다(아직 그 페이지의 점유 brick인 것만).
        Array<VoxelPageUpdate> taken(*allocator_);
        const auto live = [](const void* user, const VoxelPageUpdate& entry) noexcept {
            const VoxelClipmap& clipmap = *static_cast<const VoxelClipmap*>(user);
            return clipmap.BrickOf(entry.layer, entry.level, entry.page) == entry.brick;
        };
        auto relit = state.relight.Take(settings.relightBudget, live, &state.clipmap, taken);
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
            state.injectedLights = Move(lights);
            state.injectedLightRows = Move(lightRows);
        }

        return Result<void>::Success();
    }

    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + VoxelMaxBounces); !reserved) {
        return reserved;
    }

    state.injectedLevels = allLevels & ~state.validRadianceLevels;
    VoxelInjectInputs inputs;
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

    // 단계 0은 직접광 주입, 그 뒤는 전파다(36.4c절 VC5). atlas가 있으면 넘긴 brick만 다시 쓴다.
    const bool fresh = state.validRadianceLevels == 0;
    for (uint32 stage = 0; stage < stages; ++stage) {
        inputs.destination = radiance[stage];
        inputs.directRadiance = stage == 0 ? GraphTexture{} : radiance[0];
        inputs.previousRadiance = stage == 0 ? GraphTexture{} : radiance[stage - 1];
        auto written = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, inputs);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        radiance[stage] = written.Value();
    }

    if (fresh) {
        // 위에서 자리를 잡았다.
        RetireVoxelRadiance(state, retired);
        for (uint32 stage = 0; stage < stages; ++stage) {
            auto exported = graph.ExportTexture(radiance[stage]);
            if (!exported) {
                return Result<void>::Failure(exported.Error());
            }

            state.radianceAtlases[stage] = exported.Value();
        }

        state.radianceStages = stages;
    }

    state.frameRadiance = radiance[stages - 1];
    state.injectedLights = Move(lights);
    state.injectedLightRows = Move(lightRows);
    state.validRadianceLevels = allLevels;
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

    if (windowsSame && state.injectedBricks == 0 && state.clipmap.ChangedLevels() == 0) {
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
    Array<uint32>& indices, Array<VoxelBatchInstance>& batchInstances,
    Array<InstanceBatch>& batches, Array<uint32>& ranges) noexcept {
    Array<uint32> rows(*allocator_);
    VisibleInstances visible(*allocator_);
    Array<uint32> candidates(*allocator_);
    Array<VoxelBatchInstance> candidateInstances(*allocator_);
    for (const VoxelPageUpdate& update : state.updates) {
        // opacity와 같은 목록이다(AddVoxelViewPasses). 페이지 밖은 slice 투영이 자른다.
        if (auto collected =
                CollectVoxelPageRows(state.clipmap, state.groups, update, rows, visible);
            !collected) {
            return collected;
        }

        const DrawRows drawn(rows.View(), &visible);
        candidateInstances.Clear();
        candidates.Clear();
        if (auto listed = AppendCandidateInstances(scene, drawn, candidateInstances); !listed) {
            return listed;
        }

        const uint32 begin = static_cast<uint32>(batches.Size());
        const usize firstCandidate = indices.Size();
        auto appended = AppendInstanceBatches(
            scene, gpuScene, drawn, MeshPass::BasePass, renderer_->MaxInstanceIndices(),
            *allocator_, indices, batches, false, &candidates, 0, nullptr, 0, nullptr, 0, true);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        // 후보 번호를 인스턴스로 바꾼다. batchInstances는 indices와 나란하다.
        for (const uint32 candidate : candidates) {
            if (auto pushed = batchInstances.TryPushBack(
                    candidateInstances[candidate & InstanceCandidateIndexMask]);
                !pushed) {
                return pushed;
            }
        }

        if (appended.Value() != 0 && firstCandidate != 0) {
            // 앞선 페이지들이 목록을 다 썼다. 다음에 다시 만든다. 오래 기다린 페이지가 먼저라
            // 돌아가며 모두 채워진다.
            state.clipmap.MarkPageDirty(update);
        } else if (appended.Value() != 0 && !voxelBatchLimitReported_) {
            voxelBatchLimitReported_ = true;
            Log::Warning(LogRenderer,
                         "One voxel page has {Count} more instances than the instance index limit; "
                         "their voxels use gray albedo",
                         appended.Value());
        }

        // 지형 묶음은 메시 뒤에 붙인다(45.2.12절 TNR1d3c — 정적 층만, 그 단계의 voxel LOD 블록).
        const uint32 firstTerrain = static_cast<uint32>(batches.Size());
        const Span<const TerrainVoxelRow> terrainRows = state.terrain.Rows();
        for (usize row = 0; state.clipmap.InWindowPages(update) && row < terrainRows.Size();
             ++row) {
            const TerrainVoxelRow& terrainRow = terrainRows[row];
            if (!VoxelizesTerrainRow(terrainRow, state.settings, update)) {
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

        if (!ranges.TryPushBack(begin) || !ranges.TryPushBack(firstTerrain) ||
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

                if (state->radianceStages != 0) {
                    info.radianceAtlas = state->radianceAtlases[state->radianceStages - 1];
                }

                if (state->radianceStages > 1) {
                    info.directRadianceAtlas = state->radianceAtlases[0];
                }

                info.historyLighting = state->historyLighting;
                info.historySpecular = state->historySpecular;
                info.historyDepth = state->historyDepth;
                info.directionalOdd = state->directionalOdd;
                info.directionalEven = state->directionalEven;
                info.temporalFrame = state->temporalFrame;
                info.injectedLevels = state->injectedLevels;
                info.relightPending = state->relight.Pending();
                info.relightRounds = state->relightRounds;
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
