// 라이트맵 단위의 순서와 표본 구간의 시험(Docs/Design/Ignis 14.20.3절): 먼저 구울 할당의 것이 먼저
// 나오고 빠지거나 겹치는 단위가 없는지, 구간이 목표까지 빈틈없이 이어지는지 본다.
#include "../Private/BakeLightmapQueue.h"
#include "../Private/BakeSampleIntervals.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_lightmap_queue_tests_file {

namespace {

constexpr uint32 AllocationCount = 5;
// 할당마다의 단위 수다. 할당 2에는 남은 단위가 없다.
constexpr uint32 UnitCounts[AllocationCount] = {2, 4, 0, 1, 3};

struct QueueFixture {
    explicit QueueFixture(Allocator& allocator) noexcept
        : units(allocator), pending(allocator), batch(allocator), queue(allocator) {
        for (uint32 allocation = 0; allocation < AllocationCount; ++allocation) {
            for (uint32 index = 0; index < UnitCounts[allocation]; ++index) {
                const auto unit = static_cast<uint32>(units.Size());
                CHECK(units.TryPushBack(BakeWorkUnit{unit, allocation, {}}));
                CHECK(pending.TryPushBack(uint32{unit}));
            }
        }
    }

    bool Fill() noexcept {
        return queue.Fill(units.View(), pending.View(), AllocationCount) == ErrorCode::None;
    }

    // 묶음을 꺼내 단위 번호가 expected와 같은지 본다.
    bool Takes(Span<const uint32> priority, usize count, Span<const uint32> expected) noexcept {
        if (queue.Take(priority, count, batch) != ErrorCode::None ||
            batch.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (batch[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    Array<BakeWorkUnit> units;
    Array<uint32> pending;
    Array<uint32> batch;
    BakeLightmapQueue queue;
};

} // namespace

TEST(BakeLightmapQueue_FollowsNumbersWithoutPriority) {
    SystemAllocator allocator;
    QueueFixture fixture(allocator);
    REQUIRE(fixture.Fill());
    const uint32 first[] = {0, 1, 2, 3};
    const uint32 second[] = {4, 5, 6, 7};
    const uint32 last[] = {8, 9};
    CHECK(fixture.Takes({}, 4, first));
    CHECK((!fixture.queue.Has(0) && fixture.queue.Has(1) && !fixture.queue.Has(2)));
    CHECK(fixture.Takes({}, 4, second));
    CHECK(!fixture.queue.IsEmpty());
    CHECK(fixture.Takes({}, 4, last));
    CHECK(fixture.queue.IsEmpty());
    CHECK(fixture.Takes({}, 4, {}));
}

TEST(BakeLightmapQueue_TakesImportantAllocationsFirst) {
    SystemAllocator allocator;
    QueueFixture fixture(allocator);
    REQUIRE(fixture.Fill());
    // 범위 밖, 겹친 번호, 단위가 없는 할당은 넘어간다.
    const uint32 priority[] = {4, 900, 4, 2, 1, NumericLimits<uint32>::Max()};
    const uint32 first[] = {7, 8, 9, 2};
    CHECK(fixture.Takes(priority, 4, first));
    // 목록이 바뀌면 다음 묶음부터 따른다. 앞 할당의 나머지는 번호 순서로 돌아온다.
    const uint32 changed[] = {3};
    const uint32 second[] = {6, 0, 1, 3};
    CHECK(fixture.Takes(changed, 4, second));
    CHECK(fixture.queue.Has(1));
    const uint32 last[] = {4, 5};
    CHECK(fixture.Takes({}, 4, last));
    CHECK(fixture.queue.IsEmpty());
}

TEST(BakeLightmapQueue_TakesOnlyPendingUnits) {
    SystemAllocator allocator;
    QueueFixture fixture(allocator);
    // 이어 구우면 할당의 일부만 남는다.
    fixture.pending.Clear();
    const uint32 left[] = {1, 3, 5, 8};
    REQUIRE(fixture.pending.TryAppend(Span<const uint32>(left)));
    REQUIRE(fixture.Fill());
    CHECK((!fixture.queue.Has(3) && fixture.queue.Has(4)));
    const uint32 priority[] = {4, 1};
    const uint32 first[] = {8, 3, 5};
    const uint32 last[] = {1};
    CHECK(fixture.Takes(priority, 3, first));
    CHECK(fixture.Takes(priority, 3, last));
    CHECK(fixture.queue.IsEmpty());
}

TEST(BakeSampleIntervals_ReachTheTarget) {
    struct Case {
        uint32 target;
        uint32 draft;
        uint32 count;
        uint32 ends[4];
    };

    // 등급마다의 표본 수, 앞에 합치는 짧은 마지막 구간, 나누지 않는 적은 수다.
    const Case cases[] = {{64, 1, 3, {4, 16, 64}},
                          {256, 4, 3, {16, 64, 256}},
                          {512, 8, 3, {32, 128, 512}},
                          {2048, 16, 4, {64, 256, 1024, 2048}},
                          {100, 1, 3, {4, 16, 100}},
                          {4, 1, 1, {4}},
                          {1, 1, 1, {1}},
                          {7, 1, 1, {7}},
                          {8, 1, 2, {4, 8}}};
    for (const Case& item : cases) {
        CHECK(BakeDraftSamples(item.target) == item.draft);
        const BakeSampleIntervals intervals =
            BakeSampleIntervals::ForPreview(item.target, item.draft);
        REQUIRE(intervals.count == item.count);
        for (uint32 index = 0; index < item.count; ++index) {
            CHECK(intervals.ends[index] == item.ends[index]);
        }
    }

    const BakeSampleIntervals largest =
        BakeSampleIntervals::ForPreview(NumericLimits<int32>::Max(), 1);
    CHECK(largest.count <= BakeSampleIntervals::MaxCount);
    CHECK(largest.ends[largest.count - 1] == NumericLimits<int32>::Max());
    for (uint32 index = 1; index < largest.count; ++index) {
        CHECK(largest.ends[index] > largest.ends[index - 1]);
    }

    const BakeSampleIntervals whole = BakeSampleIntervals::Whole(77);
    CHECK((whole.count == 1 && whole.ends[0] == 77));
}

} // namespace rocks::ignis::test::bake_lightmap_queue_tests_file
