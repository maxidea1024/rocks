#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelRelightQueue.h>
#include <TestSupport/Test.h>

// voxel 시간 분할 재조명 대기 표 시험이다(Docs/Design/Renderer 36.6b절 BW5b): 순환 cursor, 예산,
// 죽은 항목 버림, 덮어 넣기, 칸 밖 거부, clipmap 페이지 나이 순서.
using namespace rocks;

namespace voxel_relight_queue_tests_file {

namespace {

constexpr uint32 TestCapacity = 8;
// 죽은 것으로 볼 brick이다(그 밖은 모두 산다).
constexpr uint32 TestDeadBrick = 2;

bool AllLive(const void*, const render::VoxelPageUpdate&) noexcept {
    return true;
}

bool SkipDead(const void*, const render::VoxelPageUpdate& entry) noexcept {
    return entry.brick != TestDeadBrick;
}

render::VoxelPageUpdate Entry(uint32 brick, int32 x = 0) noexcept {
    return render::VoxelPageUpdate{0, IntVec3(x, 0, 0), brick};
}

} // namespace

// N개를 예산 B로 꺼내면 ⌈N/B⌉ 번에 비고, cursor 순서(brick 번호 순 순환)대로 나온다.
TEST(VoxelRelightQueue_TakesInCursorOrderWithinBudget) {
    SystemAllocator allocator;
    render::VoxelRelightQueue queue(allocator);
    REQUIRE(queue.Reset(TestCapacity));
    CHECK(queue.Capacity() == TestCapacity && queue.Pending() == 0);
    for (const uint32 brick : {1u, 3u, 5u, 6u}) {
        CHECK(queue.Enqueue(Entry(brick)));
    }

    CHECK(queue.Pending() == 4);
    Array<render::VoxelPageUpdate> out(allocator);
    auto first = queue.Take(2, &AllLive, nullptr, out);
    REQUIRE(first && first.Value() == 2);
    REQUIRE(out.Size() == 2);
    CHECK(out[0].brick == 1 && out[1].brick == 3);
    CHECK(queue.Pending() == 2);
    // cursor는 brick 4 칸에서 이어 간다. 그 사이 brick 0을 넣으면 한 바퀴 끝에 나온다.
    CHECK(queue.Enqueue(Entry(0)));
    out.Clear();
    auto second = queue.Take(2, &AllLive, nullptr, out);
    REQUIRE(second && second.Value() == 2);
    CHECK(out[0].brick == 5 && out[1].brick == 6);
    out.Clear();
    auto third = queue.Take(2, &AllLive, nullptr, out);
    REQUIRE(third && third.Value() == 1);
    CHECK(out[0].brick == 0 && queue.Pending() == 0);
}

// 죽은 항목은 예산을 쓰지 않고 버린다. 같은 brick은 덮어 넣는다(대기 수 그대로). 칸 밖 brick은
// 거부한다. Remove는 대기 수를 줄인다.
TEST(VoxelRelightQueue_DropsDeadEntriesAndOverwrites) {
    SystemAllocator allocator;
    render::VoxelRelightQueue queue(allocator);
    REQUIRE(queue.Reset(TestCapacity));
    CHECK(queue.Enqueue(Entry(TestDeadBrick)));
    CHECK(queue.Enqueue(Entry(4, 1)));
    CHECK(queue.Enqueue(Entry(4, 7)));
    CHECK(queue.Pending() == 2);
    CHECK(!queue.Enqueue(Entry(TestCapacity)));
    Array<render::VoxelPageUpdate> out(allocator);
    auto taken = queue.Take(1, &SkipDead, nullptr, out);
    REQUIRE(taken && taken.Value() == 1);
    REQUIRE(out.Size() == 1);
    CHECK(out[0].brick == 4 && out[0].page == IntVec3(7, 0, 0));
    CHECK(queue.Pending() == 0);

    CHECK(queue.Enqueue(Entry(5)));
    queue.Remove(5);
    queue.Remove(TestCapacity);
    CHECK(queue.Pending() == 0);
    queue.Clear();
    out.Clear();
    auto none = queue.Take(4, &AllLive, nullptr, out);
    CHECK(none && none.Value() == 0 && out.IsEmpty());
}

// 재조명 예산이 있으면 TakeUpdates는 오래 voxel화하지 않은 페이지를 먼저 고른다(계속 바뀌는
// 페이지가 독점하지 않는다). 예산 0이면 가까운 페이지가 먼저다(지금 순서).
TEST(VoxelRelightQueue_ClipmapPrefersOlderPagesWithBudget) {
    SystemAllocator allocator;
    const render::VoxelBounds occupied[] = {
        render::VoxelBounds{Vec3d(10.0, 10.0, 10.0), Vec3d(20.0, 20.0, 20.0)},
        render::VoxelBounds{Vec3d(300.0, 10.0, 10.0), Vec3d(310.0, 20.0, 20.0)}};
    for (const uint32 budget : {0u, 4u}) {
        render::VoxelConeTracingSettings settings;
        settings.levels = 2;
        settings.pagesPerAxis = 4;
        settings.minVoxelSize = 10.0f;
        settings.relightBudget = budget;
        render::VoxelClipmap clipmap(allocator);
        REQUIRE(clipmap.Configure(settings));
        clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupied);
        Array<render::VoxelPageUpdate> updates(allocator);
        clipmap.TakeUpdates(8, updates);
        REQUIRE(updates.Size() == 3);
        // 단계 0 페이지 (0, 0, 0)을 다시 고르고, 그것만 또 바뀐다(계속 움직이는 물체).
        clipmap.MarkDirty(Vec3d(-100.0, 0.0, 0.0), Vec3d(320.0, 30.0, 30.0));
        clipmap.TakeUpdates(1, updates);
        REQUIRE(updates.Size() == 1);
        CHECK(updates[0].level == 0 && updates[0].page == IntVec3(0, 0, 0));
        clipmap.MarkPageDirty(0, IntVec3(0, 0, 0));
        clipmap.TakeUpdates(1, updates);
        REQUIRE(updates.Size() == 1);
        // 예산 0: 가까운 (0, 0, 0)이 또 먼저다. 예산 4: 오래된 (1, 0, 0)이 먼저다.
        CHECK(updates[0].level == 0);
        CHECK(updates[0].page == (budget == 0 ? IntVec3(0, 0, 0) : IntVec3(1, 0, 0)));
    }
}

} // namespace voxel_relight_queue_tests_file
