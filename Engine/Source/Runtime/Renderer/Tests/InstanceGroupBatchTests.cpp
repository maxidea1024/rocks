#include "InstanceGroupBench.h"

#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullLists.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 그리기 목록 시험이다(Docs/Design/Renderer 55.8절 시험 5·6, RSI2a): 음수 scale
// 나누기, 낱개 메시와 합치기, 후보 번호, 보이는 chunk, velocity, 상한에서 자르기, 투명.
using namespace rocks;

namespace instance_group_batch_tests_file {

using render::DrawRows;
using render::InstanceBatch;
using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceTransform;
using render::SceneChangeList;
using render::VisibleInstanceChunk;
using render::VisibleInstanceGroup;
using render::VisibleInstances;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;

// 행 0은 자리 70개인 묶음이고 자리 0, 2, 3, 69에 인스턴스가 있다. 자리 2는 뒤집혔다. 행 1은 같은
// 메시의 낱개 인스턴스다.
struct BatchScene : GroupBench {
    explicit BatchScene(uint32 maxRows = 4096, uint32 growthRows = 4096) noexcept
        : GroupBench(maxRows, growthRows), indices(allocator), candidates(allocator),
          batches(allocator) {
    }

    bool Fill(Span<const render::RenderMaterialId> materialIds) noexcept {
        GroupUpdate update(allocator, GroupId(0), GroupValues(70));
        update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
        update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
        update.Spawn(3, GroupLocalAt(300.0, 0.0, 0.0));
        update.Spawn(69, GroupLocalAt(6900.0, 0.0, 0.0));
        RenderInstanceAdd adds[] = {
            {GroupId(0), Desc(Mat4d::Identity())},
            {GroupId(1), Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)}};
        adds[0].desc.sectionMaterials = materialIds;
        adds[1].desc.sectionMaterials = materialIds;
        SceneChangeList changes;
        changes.adds = adds;
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        return Apply(changes);
    }

    // rows의 pass 묶음을 새로 만든다. 성공 값은 그리지 못한 인스턴스 수다.
    Result<uint32> Build(const DrawRows& rows, MeshPass pass, bool movingOnly = false,
                         usize maxIndices = 1024) noexcept {
        indices.Clear();
        candidates.Clear();
        batches.Clear();
        return render::AppendInstanceBatches(scene, gpu, rows, pass, maxIndices, allocator, indices,
                                             batches, movingOnly, &candidates);
    }

    // 묶음 자리의 GPU 행이다.
    uint32 SlotGpuRow(uint32 slot) const noexcept {
        return gpu.GroupRowsOf(0).first + slot;
    }

    bool Is(usize index, uint32 gpuRow, uint32 candidate) const noexcept {
        return index < indices.Size() && indices[index] == gpuRow && candidates[index] == candidate;
    }

    // 목록의 모든 후보 번호가 후보 목록에서 같은 GPU 행을 가리키는가다.
    bool CandidatesMatch(const DrawRows& rows) noexcept {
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

    Array<uint32> indices;
    Array<uint32> candidates;
    Array<InstanceBatch> batches;
};

constexpr uint32 Rows[] = {0, 1};

TEST(InstanceGroupBatch_SplitsMirroredSlots) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    auto undrawn = bench.Build(Rows, MeshPass::PositionDepth);
    REQUIRE(undrawn && undrawn.Value() == 0);
    // 뒤집히지 않은 자리와 낱개 메시가 한 묶음이고, 뒤집힌 자리는 반대 컬 방향의 묶음이다.
    REQUIRE(bench.batches.Size() == 2 && bench.indices.Size() == 5);
    CHECK(bench.batches[0].cull == graphics::CullMode::Back && bench.batches[0].count == 4);
    CHECK(bench.batches[1].cull == graphics::CullMode::Front && bench.batches[1].count == 1);
    CHECK(bench.batches[1].offset == 4);
    // 후보 번호는 묶음의 점유한 자리 순번이고, 낱개 행은 그다음 번호다.
    CHECK(bench.Is(0, bench.SlotGpuRow(0), 0) && bench.Is(1, bench.SlotGpuRow(3), 2));
    CHECK(bench.Is(2, bench.SlotGpuRow(69), 3) && bench.Is(3, bench.gpu.GpuRowOf(1), 4));
    CHECK(bench.Is(4, bench.SlotGpuRow(2), 1));
    CHECK(render::CountCandidates(bench.scene, Rows) == 5 && bench.CandidatesMatch(Rows));

    // primitive를 뒤집으면 묶음의 두 쪽이 바뀐다.
    const RenderInstanceTransform mirrored{GroupId(0), Mat4d::Scale(Vec3d(1.0, -1.0, 1.0)), Vec3d(),
                                           true};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&mirrored, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth) && bench.batches.Size() == 2);
    CHECK(bench.batches[0].cull == graphics::CullMode::Back && bench.batches[0].count == 2);
    CHECK(bench.Is(0, bench.SlotGpuRow(2), 1) && bench.Is(1, bench.gpu.GpuRowOf(1), 4));
    CHECK(bench.batches[1].count == 3 && bench.CandidatesMatch(Rows));
}

// 보이는 chunk만 그린다. 후보 번호도 보이는 인스턴스에서만 센다.
TEST(InstanceGroupBatch_DrawsTheVisibleChunks) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    VisibleInstances visible(bench.allocator);
    REQUIRE(visible.groups.TryPushBack(VisibleInstanceGroup{0, 0, 1, 1}));
    REQUIRE(visible.chunks.TryPushBack(VisibleInstanceChunk{1, 0}));
    const DrawRows rows(Rows, &visible);
    REQUIRE(bench.Build(rows, MeshPass::PositionDepth) && bench.batches.Size() == 1);
    REQUIRE(bench.indices.Size() == 2);
    CHECK(bench.Is(0, bench.SlotGpuRow(69), 0) && bench.Is(1, bench.gpu.GpuRowOf(1), 1));
    CHECK(bench.CandidatesMatch(rows));

    // 보이는 chunk가 없는 묶음은 후보도 없다.
    visible.groups[0] = VisibleInstanceGroup{0, 0, 0, 0};
    REQUIRE(bench.Build(rows, MeshPass::PositionDepth));
    REQUIRE(bench.indices.Size() == 1);
    CHECK(bench.Is(0, bench.gpu.GpuRowOf(1), 0) && bench.CandidatesMatch(rows));
}

// velocity는 움직인 자리만, primitive가 움직이면 모든 자리다. 후보 번호는 depth와 같다.
TEST(InstanceGroupBatch_VelocityTakesMovingSlots) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.batches.IsEmpty());

    GroupUpdate moved(bench.allocator, GroupId(0), GroupValues(70));
    moved.Place(3, GroupLocalAt(301.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(moved.View()));
    CHECK(bench.scene.InstanceGroup(0)->MovingMask(0) == uint64{1} << 3);
    CHECK(bench.scene.InstanceGroup(0)->MovingMask(1) == 0);
    CHECK(render::HasInstanceVelocity(bench.scene, 0));
    CHECK(!render::EveryInstanceHasVelocity(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    REQUIRE(bench.indices.Size() == 1);
    CHECK(bench.Is(0, bench.SlotGpuRow(3), 2) && bench.CandidatesMatch(Rows));

    const RenderInstanceTransform transform{GroupId(0), Mat4d::Translation(Vec3d(5.0, 0.0, 0.0)),
                                            Vec3d(), false};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(render::EveryInstanceHasVelocity(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.indices.Size() == 4 && bench.CandidatesMatch(Rows));

    // 멈춘 다음 프레임에는 없다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.indices.IsEmpty());
}

// 상한을 넘으면 들어가는 데까지 그리고 나머지 수를 돌려준다.
TEST(InstanceGroupBatch_CutsAtTheIndexLimit) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    auto undrawn = bench.Build(Rows, MeshPass::PositionDepth, false, 3);
    REQUIRE(undrawn && undrawn.Value() == 2);
    REQUIRE(bench.batches.Size() == 1 && bench.batches[0].count == 3);
    CHECK(bench.indices.Size() == 3 && bench.CandidatesMatch(Rows));
}

// 자라는 묶음은 버퍼가 늘 때까지 가진 행만 그린다. 후보 번호는 어긋나지 않는다.
TEST(InstanceGroupBatch_WaitingSlotsAreNotDrawn) {
    BatchScene bench(100000, 128);
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.HasAllRows(bench.scene, 0) && bench.gpu.HasAllRows(bench.scene, 1));
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(1000));
    grow.Spawn(999, GroupLocalAt(99900.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(grow.View()));
    REQUIRE(bench.gpu.GroupRowsOf(0).count < 1000);
    CHECK(!bench.gpu.HasAllRows(bench.scene, 0) && bench.gpu.HasAllRows(bench.scene, 1));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth));
    CHECK(bench.indices.Size() == 5 && bench.CandidatesMatch(Rows));
    CHECK(render::CountCandidates(bench.scene, Rows) == 6);

    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.HasAllRows(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth));
    CHECK(bench.indices.Size() == 6 && bench.CandidatesMatch(Rows));
}

// 투명은 묶음 하나가 정렬 단위다. 뒤집힌 자리는 바로 뒤의 그리기다.
TEST(InstanceGroupBatch_TranslucentGroupSortsAsOne) {
    // 머티리얼 테이블은 desc의 배열을 가리키기만 한다.
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    const renderer_test::TestMaterial glass(allocator, options);
    BatchScene bench;
    REQUIRE(bench.ready);
    const render::RenderMaterialId glassId{SlotHandle{1, 1}};
    REQUIRE(glass.ready && bench.materials.table.Add(glassId, glass.Desc()));
    REQUIRE(bench.Fill(Span<const render::RenderMaterialId>(&glassId, 1)));
    // 묶음의 합친 경계 중심은 X 3451 근처, 낱개는 X 1이다. 카메라에서 먼 쪽이 먼저다.
    const auto build = [&bench](const Vec3d& camera) noexcept {
        bench.indices.Clear();
        bench.candidates.Clear();
        bench.batches.Clear();
        return render::AppendTranslucentBatches(bench.scene, bench.gpu, Rows, MeshPass::Translucent,
                                                camera, 1024, bench.allocator, bench.indices,
                                                bench.batches, &bench.candidates)
            .IsOk();
    };
    REQUIRE(build(Vec3d()) && bench.batches.Size() == 3 && bench.indices.Size() == 5);
    CHECK(bench.batches[0].count == 3 && bench.batches[0].cull == graphics::CullMode::Back);
    CHECK(bench.batches[1].count == 1 && bench.batches[1].cull == graphics::CullMode::Front);
    CHECK(bench.batches[2].count == 1 && bench.indices[4] == bench.gpu.GpuRowOf(1));
    CHECK(bench.indices[0] == bench.SlotGpuRow(0) && bench.indices[3] == bench.SlotGpuRow(2));
    REQUIRE(build(Vec3d(4000.0, 0.0, 0.0)) && bench.batches.Size() == 3);
    CHECK(bench.indices[0] == bench.gpu.GpuRowOf(1) && bench.batches[1].count == 3);
}

} // namespace instance_group_batch_tests_file
