#pragma once

#include "InstanceGroupBench.h"

#include <Core/Containers/Array.h>
#include <RenderData/RenderInstanceLods.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullLists.h>
#include <Renderer/InstanceLodSelection.h>
#include <Task/WorkerScheduler.h>

// 인스턴스 묶음의 LOD 시험이 같이 쓰는 도구다(Docs/Design/Renderer 55.6절).
namespace rocks::renderer_test {

// 목록의 순번마다의 메시다. 첫 메시가 묶음의 메시이고, 둘째 메시만 섹션이 둘이다.
inline constexpr render::RenderMeshId LodMeshIds[] = {GroupBench::MeshId,
                                                      render::RenderMeshId{SlotHandle{1, 1}},
                                                      render::RenderMeshId{SlotHandle{2, 1}}};
inline constexpr uint32 LodSectionCounts[] = {1, 2, 1};
// 목록의 순번마다의 LOD 번호다. 순번과 번호를 섞어 쓰면 시험이 드러낸다.
inline constexpr uint32 LodNumbers[] = {0, 2, 5};
inline constexpr float LodScreenSizes[] = {1.0f, 0.3f, 0.1f};
inline constexpr render::RenderMaterialId LodDrawMaterials[] = {DrawMaterialId, DrawMaterialId};

// 배율 0.5(화각 90도, 정사각형 화면)의 원근 카메라다. 반지름 r의 구는 거리 r ÷ 0.3부터 둘째 LOD,
// r ÷ 0.1부터 셋째 LOD다.
inline render::InstanceLodCamera LodCameraAt(double x, double y = 0.0, double z = 0.0) noexcept {
    render::InstanceLodCamera camera;
    camera.location = Vec3d(x, y, z);
    camera.screenScale = 0.5;
    return camera;
}

inline render::RenderInstanceGroupValues
LodGroupValues(uint32 slotCount, render::RenderInstanceLodSelection selection =
                                     render::RenderInstanceLodSelection::Instance) noexcept {
    render::RenderInstanceGroupValues values = GroupValues(slotCount);
    values.lodSelection = selection;
    return values;
}

// LOD 셋의 목록이다. materials는 순번마다의 섹션 머티리얼이며 비우면 DrawMaterialId다.
struct LodList {
    LodList() noexcept {
        for (uint32 order = 0; order < 3; ++order) {
            lods[order] = {
                LodNumbers[order], LodMeshIds[order],
                Span<const render::RenderMaterialId>(LodDrawMaterials, LodSectionCounts[order]),
                LodScreenSizes[order]};
        }
    }

    Span<const render::RenderInstanceLod> View() const noexcept {
        return lods;
    }

    render::RenderInstanceLod lods[3];
};

// GroupBench에 LOD 메시 둘과 그리기 목록을 더한 것이다.
struct InstanceLodBench : GroupBench {
    InstanceLodBench() noexcept
        : scheduler(allocator), selection(allocator), indices(allocator), candidates(allocator),
          batches(allocator) {
        twoSections[0] = render::RenderMeshSection{0, 36};
        twoSections[1] = render::RenderMeshSection{36, 36};
        render::RenderMeshDesc coarse = mesh;
        ready = ready && meshes.Add(LodMeshIds[2], coarse).IsOk();
        coarse.sections = Span<const render::RenderMeshSection>(twoSections, 2);
        ready = ready && meshes.Add(LodMeshIds[1], coarse).IsOk();
    }

    bool SendLods(render::RenderInstanceId id,
                  Span<const render::RenderInstanceLod> lods) noexcept {
        const render::RenderInstanceLods list{id, lods};
        render::SceneChangeList changes;
        changes.instanceLods = Span<const render::RenderInstanceLods>(&list, 1);
        return Apply(changes);
    }

    // 자리 0, 2, 3, 69에 인스턴스가 있는 묶음(행 0)과 같은 메시의 낱개 인스턴스(행 1)다. 자리 2는
    // 뒤집혔다. (−50, 0, 0)의 카메라에서 자리 0과 2는 첫 LOD, 3은 둘째, 69는 셋째다.
    bool Fill(Span<const render::RenderInstanceLod> lods = LodList().View()) noexcept {
        GroupUpdate update(allocator, GroupId(0), LodGroupValues(70));
        update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
        update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
        update.Spawn(3, GroupLocalAt(300.0, 0.0, 0.0));
        update.Spawn(69, GroupLocalAt(6900.0, 0.0, 0.0));
        render::RenderInstanceAdd adds[] = {
            {GroupId(0), Desc(Mat4d::Identity())},
            {GroupId(1), Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)}};
        adds[0].desc.sectionMaterials = lods[0].sectionMaterials;
        adds[1].desc.sectionMaterials = lods[0].sectionMaterials;
        const render::RenderInstanceLods list{GroupId(0), lods};
        render::SceneChangeList changes;
        changes.adds = adds;
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        changes.instanceLods = Span<const render::RenderInstanceLods>(&list, 1);
        return Apply(changes);
    }

    bool Select(Span<const render::InstanceLodCamera> cameras, uint64 cameraKey = 1) noexcept {
        return selection.Select(scene, cameras, cameraKey, frame, scheduler, allocator).IsOk();
    }

    bool SelectFrom(double x, double y = 0.0, double z = 0.0) noexcept {
        const render::InstanceLodCamera camera = LodCameraAt(x, y, z);
        return Select(Span<const render::InstanceLodCamera>(&camera, 1));
    }

    // 자리의 LOD 순번이다. 판정하지 않은 묶음이거나, 자리가 LOD 하나에 있지 않거나, 순번을 묻는
    // 함수의 답이 다르면 99다.
    uint32 OrderOf(uint32 row, uint32 slot) const noexcept {
        const render::InstanceGroupLods* const group = selection.Find(row);
        uint32 found = 99;
        for (uint32 order = 0; group != nullptr && order < render::RenderMaxInstanceLods; ++order) {
            const uint64 slots =
                selection.SlotsOf(*group, slot / render::InstanceChunkSlots, order);
            if ((slots >> (slot % render::InstanceChunkSlots) & 1) != 0) {
                if (found != 99) {
                    return 99;
                }

                found = order;
            }
        }

        return found != 99 && selection.OrderOf(*group, slot) != found ? 99 : found;
    }

    void ClearDraws() noexcept {
        indices.Clear();
        candidates.Clear();
        batches.Clear();
    }

    Result<uint32> Build(const render::DrawRows& rows, render::MeshPass pass,
                         bool movingOnly = false, usize maxIndices = 1024) noexcept {
        ClearDraws();
        return render::AppendInstanceBatches(scene, gpu, rows, pass, maxIndices, allocator, indices,
                                             batches, movingOnly, &candidates);
    }

    // 목록의 모든 후보 번호가 후보 목록에서 같은 GPU 행을 가리키는가다.
    bool CandidatesMatch(const render::DrawRows& rows) noexcept {
        Array<uint32> culled(allocator);
        if (!culled.TryResize(render::CountCandidates(scene, rows))) {
            return false;
        }

        render::FillInstanceCullCandidates(scene, gpu, rows, culled.View());
        bool match = indices.Size() == candidates.Size();
        for (usize index = 0; index < indices.Size() && match; ++index) {
            const uint32 candidate = candidates[index] & render::InstanceCandidateIndexMask;
            match = candidate < culled.Size() && culled[candidate] == indices[index];
        }

        return match;
    }

    // 묶음(행 0)의 자리를 mesh의 section으로 그린 횟수다.
    uint32 DrawsOf(uint32 slot, render::RenderMeshId drawn, uint32 drawnSection) const noexcept {
        const uint32 gpuRow = gpu.GroupRowsOf(0).first + slot;
        uint32 count = 0;
        for (const render::InstanceBatch& batch : batches) {
            for (uint32 at = 0; at < batch.count; ++at) {
                count += batch.mesh == drawn && batch.section == drawnSection &&
                                 indices[batch.offset + at] == gpuRow
                             ? 1u
                             : 0u;
            }
        }

        return count;
    }

    WorkerScheduler scheduler;
    render::RenderMeshSection twoSections[2];
    render::InstanceLodSelection selection;
    Array<uint32> indices;
    Array<uint32> candidates;
    Array<render::InstanceBatch> batches;
};

} // namespace rocks::renderer_test
