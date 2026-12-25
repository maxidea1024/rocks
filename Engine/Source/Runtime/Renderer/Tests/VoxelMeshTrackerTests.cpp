#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VoxelMeshTracker.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// VCT의 메시 점유·바뀜 추적 시험이다(Docs/Design/Renderer 55.5절 RSI3a): 묶음은 chunk마다 점유하고
// 바뀐 chunk만 다시 만든다. 건너뛴 프레임, 층, 빠지는 행, 페이지 목록, 할당 실패도 본다.
using namespace rocks;

namespace voxel_mesh_tracker_tests_file {

using render::RenderInstanceAdd;
using render::RenderInstanceFlagsUpdate;
using render::RenderInstanceTransform;
using render::SceneChangeList;
using render::VisibleInstances;
using render::VoxelBounds;
using render::VoxelMeshChange;
using render::VoxelMeshTracker;
using renderer_test::AllSlots;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::MakeLinePayload;

namespace {

// 자리 130개를 X로 1000 cm마다 놓는다: chunk 셋(자리 64, 64, 2개)이다.
constexpr uint32 Slots = 130;
constexpr double Step = 1000.0;
constexpr uint32 CustomFloats = 1;
// chunk 상자는 float로 바깥쪽 반올림한다.
constexpr double RoundingSlack = 0.05;
// GroupBench 메시 상자의 X 범위다(중심 1, 반 크기 10).
constexpr double MeshMinX = -9.0;
constexpr double MeshMaxX = 11.0;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= RoundingSlack;
}

struct TrackerScene : GroupBench {
    TrackerScene() noexcept : tracker(allocator) {
    }

    // 행 0에 묶음을 넣는다.
    bool Fill(uint32 flags = render::RenderInstanceVisible) noexcept {
        RenderInstanceAdd add{GroupId(0), Desc(Mat4d::Identity())};
        add.desc.flags = flags;
        const render::RenderInstanceGroupUpdate update =
            AllSlots(GroupId(0), GroupValues(Slots, CustomFloats),
                     MakeLinePayload(allocator, Slots, Step, CustomFloats));
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update, 1);
        return Apply(changes);
    }

    bool MoveSlot(uint32 slot, double x) noexcept {
        GroupUpdate update(allocator, GroupId(0), GroupValues(Slots, CustomFloats));
        update.Place(slot, GroupLocalAt(x, 0.0, 0.0));
        return ApplyUpdate(update.View());
    }

    bool MovePrimitive(const Vec3d& position) noexcept {
        const RenderInstanceTransform moved{GroupId(0), Mat4d::Translation(position), position,
                                            false};
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        return Apply(changes);
    }

    bool SetFlags(uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{GroupId(0), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return Apply(changes);
    }

    bool Idle() noexcept {
        return Apply(SceneChangeList{});
    }

    bool Track() noexcept {
        return tracker.Update(scene).IsOk();
    }

    // 바뀐 영역 index가 movable 층의 상자 [minX, maxX]인가다.
    bool Is(usize index, double minX, double maxX, bool movable = false,
            bool onlyMaterial = false) const noexcept {
        const VoxelMeshChange& change = tracker.Changes()[index];
        return Near(change.bounds.min.x, minX) && Near(change.bounds.max.x, maxX) &&
               change.movable == movable && change.onlyMaterial == onlyMaterial;
    }

    VoxelMeshTracker tracker;
};

double ChunkMin(uint32 chunk) noexcept {
    return chunk * render::InstanceChunkSlots * Step + MeshMinX;
}

double SlotMax(uint32 slot) noexcept {
    return slot * Step + MeshMaxX;
}

} // namespace

// 묶음은 chunk마다 점유하고, 바뀐 자리의 chunk만 다시 만든다.
TEST(VoxelMesh_TracksChunksOfAGroup) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Span<const VoxelBounds> occupied = bench.tracker.Occupied(false);
    REQUIRE(occupied.Size() == 3 && bench.tracker.Occupied(true).IsEmpty());
    CHECK(Near(occupied[0].min.x, ChunkMin(0)) && Near(occupied[0].max.x, SlotMax(63)));
    CHECK(Near(occupied[1].min.x, ChunkMin(1)) && Near(occupied[1].max.x, SlotMax(127)));
    CHECK(Near(occupied[2].min.x, ChunkMin(2)) && Near(occupied[2].max.x, SlotMax(129)));
    REQUIRE(bench.tracker.Changes().Size() == 3);
    CHECK(bench.Is(0, ChunkMin(0), SlotMax(63)) && bench.Is(2, ChunkMin(2), SlotMax(129)));

    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty() && bench.tracker.Occupied(false).Size() == 3);

    // 자리 127은 chunk 1의 끝이다. 옛 상자와 새 상자가 나온다.
    REQUIRE(bench.MoveSlot(127, 127500.0) && bench.Track());
    REQUIRE(bench.tracker.Changes().Size() == 2);
    CHECK(bench.Is(0, ChunkMin(1), SlotMax(127)) && bench.Is(1, ChunkMin(1), 127500.0 + MeshMaxX));

    // 다음 프레임은 이전 행렬만 맞춘다. 그림은 그대로다.
    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty());

    // custom data만 바뀌면 모양은 그대로다.
    GroupUpdate custom(bench.allocator, GroupId(0), GroupValues(Slots, CustomFloats));
    const float value[CustomFloats] = {-3.0f};
    custom.Custom(5, value);
    REQUIRE(bench.ApplyUpdate(custom.View()) && bench.Track());
    REQUIRE(bench.tracker.Changes().Size() == 1);
    CHECK(bench.Is(0, ChunkMin(0), SlotMax(63), false, true));

    // chunk 2를 비우면 점유에서 빠지고 옛 상자만 다시 만든다.
    GroupUpdate emptied(bench.allocator, GroupId(0), GroupValues(Slots, CustomFloats));
    GroupUpdate::Push(emptied.emptied, 128u);
    GroupUpdate::Push(emptied.emptied, 129u);
    REQUIRE(bench.ApplyUpdate(emptied.View()) && bench.Track());
    REQUIRE(bench.tracker.Changes().Size() == 1);
    CHECK(bench.Is(0, ChunkMin(2), SlotMax(129)));
    CHECK(bench.tracker.Occupied(false).Size() == 2);
}

// primitive가 움직이면 모든 chunk의 옛 상자와 새 상자다.
TEST(VoxelMesh_PrimitiveMoveTakesEveryChunk) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    REQUIRE(bench.MovePrimitive(Vec3d(0.0, 0.0, 50.0)) && bench.Track());
    REQUIRE(bench.tracker.Changes().Size() == 6);
    for (usize index = 0; index < 6; ++index) {
        // 메시 상자의 Z는 [-27, 33]이다.
        const double lift = index % 2 == 0 ? 0.0 : 50.0;
        CHECK(Near(bench.tracker.Changes()[index].bounds.min.z, -27.0 + lift));
        CHECK(!bench.tracker.Changes()[index].onlyMaterial);
    }

    CHECK(bench.Is(4, ChunkMin(2), SlotMax(129)) && bench.Is(5, ChunkMin(2), SlotMax(129)));
    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty());
}

// 보지 않은 프레임의 변화도 다음 Update가 함께 낸다.
TEST(VoxelMesh_CatchesUpAfterSkippedFrames) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    REQUIRE(bench.MoveSlot(3, 3500.0) && bench.MoveSlot(129, 129500.0) && bench.Idle());
    REQUIRE(bench.Track());
    // chunk 0의 상자는 그대로지만(자리 3은 안쪽이다) 내용이 바뀌었다.
    REQUIRE(bench.tracker.Changes().Size() == 4);
    CHECK(bench.Is(0, ChunkMin(0), SlotMax(63)) && bench.Is(1, ChunkMin(0), SlotMax(63)));
    CHECK(bench.Is(2, ChunkMin(2), SlotMax(129)) && bench.Is(3, ChunkMin(2), 129500.0 + MeshMaxX));

    // 같은 프레임을 다시 보면 바뀐 것이 없다.
    REQUIRE(bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty() && bench.tracker.Occupied(false).Size() == 3);

    // 움직였다가 제자리로 돌아온 것은 바뀐 것이 아니다.
    REQUIRE(bench.MoveSlot(70, 1.0) && bench.MoveSlot(70, 70.0 * Step) && bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty());
}

// 동적 층으로 옮기면 옛 상자는 정적 층, 새 상자는 동적 층이다. 간접 조명에서 뺀 행은 묶음도 낱개도
// 넣지 않는다.
TEST(VoxelMesh_FlagsPickTheLayer) {
    constexpr uint32 Visible = render::RenderInstanceVisible;
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    REQUIRE(bench.SetFlags(Visible | render::RenderInstanceMovable) && bench.Track());
    CHECK(bench.tracker.Occupied(false).IsEmpty() && bench.tracker.Occupied(true).Size() == 3);
    REQUIRE(bench.tracker.Changes().Size() == 6);
    CHECK(bench.Is(0, ChunkMin(0), SlotMax(63), false) &&
          bench.Is(1, ChunkMin(0), SlotMax(63), true));

    const uint32 excluded[] = {0u, Visible | render::RenderInstanceNoDistanceField,
                               Visible | render::RenderInstanceNoDynamicIndirect};
    for (const uint32 flags : excluded) {
        REQUIRE(bench.SetFlags(flags) && bench.Track());
        CHECK(bench.tracker.Occupied(false).IsEmpty() && bench.tracker.Occupied(true).IsEmpty());
        CHECK(bench.tracker.Changes().Size() == 3);
        REQUIRE(bench.SetFlags(Visible) && bench.Track());
        CHECK(bench.tracker.Occupied(false).Size() == 3);
    }

    RenderInstanceAdd single{GroupId(1),
                             bench.Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)};
    single.desc.flags = Visible | render::RenderInstanceNoDynamicIndirect;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&single, 1);
    REQUIRE(bench.Apply(changes) && bench.Track());
    CHECK(bench.tracker.Changes().IsEmpty() && bench.tracker.Occupied(false).Size() == 3);
}

// 페이지 목록은 겹치는 chunk만 갖고, 그 목록으로 만든 묶음은 그 chunk의 인스턴스만 그린다.
TEST(VoxelMesh_PageTakesOverlappingChunks) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill());
    // 행 1은 X 64000의 낱개, 행 2는 같은 곳의 동적 낱개다.
    const Mat4d place = Mat4d::Translation(Vec3d(64000.0, 0.0, 0.0));
    RenderInstanceAdd singles[] = {
        {GroupId(1), bench.Desc(place, render::RenderInstanceKind::StaticMesh)},
        {GroupId(2), bench.Desc(place, render::RenderInstanceKind::StaticMesh)}};
    singles[1].desc.flags |= render::RenderInstanceMovable;
    SceneChangeList changes;
    changes.adds = singles;
    REQUIRE(bench.Apply(changes) && bench.Track());
    CHECK(bench.tracker.Changes().Size() == 5);

    Array<uint32> rows(bench.allocator);
    VisibleInstances instances(bench.allocator);
    const VoxelBounds page{Vec3d(63900.0, -100.0, -100.0), Vec3d(64100.0, 100.0, 100.0)};
    REQUIRE(bench.tracker.AppendPageRows(page, false, rows, instances));
    REQUIRE(rows.Size() == 2 && rows[0] == 0 && rows[1] == 1);
    REQUIRE(instances.groups.Size() == 1 && instances.chunks.Size() == 1);
    CHECK(instances.groups[0].row == 0 && instances.groups[0].instanceCount == 64);
    CHECK(instances.chunks[0].chunk == 1 && instances.chunks[0].firstInstance == 0);
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto undrawn = render::AppendInstanceBatches(
        bench.scene, bench.gpu, render::DrawRows(rows.View(), &instances),
        render::MeshPass::BasePass, 1024, bench.allocator, indices, batches);
    REQUIRE(undrawn && undrawn.Value() == 0);
    CHECK(indices.Size() == 65);

    // chunk 0과 1에 걸친 페이지다.
    rows.Clear();
    instances.Clear();
    const VoxelBounds wide{Vec3d(62000.0, -100.0, -100.0), Vec3d(64100.0, 100.0, 100.0)};
    REQUIRE(bench.tracker.AppendPageRows(wide, false, rows, instances));
    REQUIRE(instances.chunks.Size() == 2);
    CHECK(instances.chunks[1].chunk == 1 && instances.chunks[1].firstInstance == 64);
    CHECK(instances.groups[0].instanceCount == 128 && instances.groups[0].chunkCount == 2);

    // chunk 1과 2 사이의 빈틈에는 행이 없다. 묶음의 합친 상자 안이다.
    rows.Clear();
    instances.Clear();
    const VoxelBounds gap{Vec3d(127300.0, -100.0, -100.0), Vec3d(127700.0, 100.0, 100.0)};
    REQUIRE(bench.tracker.AppendPageRows(gap, false, rows, instances));
    CHECK(rows.IsEmpty() && instances.groups.IsEmpty() && instances.chunks.IsEmpty());

    REQUIRE(bench.tracker.AppendPageRows(page, true, rows, instances));
    CHECK(rows.Size() == 1 && rows[0] == 2 && instances.groups.IsEmpty());
}

// 할당이 실패하면 결과는 비고, 다음 Update가 놓친 바뀜까지 낸다.
TEST(VoxelMesh_FailedUpdateLosesNothing) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill());
    bool finished = false;
    for (uint32 attempt = 1; attempt <= 64 && !finished; ++attempt) {
        test::NFailAllocator failing(bench.allocator);
        VoxelMeshTracker tracker(failing);
        failing.FailOnAttempt(attempt);
        finished = tracker.Update(bench.scene).IsOk();
        failing.DisableFailure();
        if (!finished) {
            CHECK(tracker.Changes().IsEmpty() && tracker.Occupied(false).IsEmpty());
            REQUIRE(tracker.Update(bench.scene));
        }

        CHECK(tracker.Changes().Size() == 3 && tracker.Occupied(false).Size() == 3);
    }

    CHECK(finished);
}

} // namespace voxel_mesh_tracker_tests_file
