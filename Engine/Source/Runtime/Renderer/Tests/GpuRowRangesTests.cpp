#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/ElementRangeList.h>
#include <Renderer/GpuRowRanges.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// GPU 행 구간 할당기 시험이다(Docs/Design/Renderer 55.4절, 55.8절 시험 1): 행마다 상태를 적은
// 단순한 모형과 무작위로 대조한다. 모형은 가장 낮은 빈 구간을 행을 하나씩 세어 찾는다.
using namespace rocks;

namespace gpu_row_ranges_tests_file {

using render::ElementRange;
using render::ElementRangeAllocator;
using render::GpuRowRanges;

constexpr uint32 FrameSlots = 3;

// 행마다 언제부터 다시 줄 수 있는가를 적는다.
struct RowModel {
    static constexpr uint64 Taken = ~uint64{0};

    RowModel(Allocator& allocator, uint32 capacity) noexcept : freeAt(allocator) {
        (void)freeAt.TryResize(capacity);
    }

    // frame에 이어진 count행이 비어 있는 가장 낮은 곳이다.
    uint32 FirstFit(uint32 count, uint64 frame) const noexcept {
        uint32 run = 0;
        for (uint32 row = 0; row < freeAt.Size(); ++row) {
            run = freeAt[row] <= frame ? run + 1 : 0;
            if (run == count) {
                return row + 1 - count;
            }
        }

        return GpuRowRanges::None;
    }

    void Set(const ElementRange& range, uint64 value) noexcept {
        for (uint32 row = range.first; row < range.first + range.count; ++row) {
            freeAt[row] = value;
        }
    }

    Array<uint64> freeAt;
};

TEST(GpuRowRanges_MatchesRowByRowModel) {
    SystemAllocator allocator;
    for (uint64 seed = 1; seed <= 20; ++seed) {
        RandomStream random(seed);
        const uint32 capacity = 200;
        GpuRowRanges rows(allocator, capacity, FrameSlots);
        RowModel model(allocator, capacity);
        Array<ElementRange> live(allocator);
        uint32 highWater = 0;
        bool same = true;
        for (uint64 frame = 1; frame <= 300 && same; ++frame) {
            const uint32 releases =
                live.IsEmpty() ? 0u : random.NextUInt32() % (static_cast<uint32>(live.Size()) + 1);
            const uint32 takes = random.NextUInt32() % 6;
            REQUIRE(rows.Reserve(takes, releases));
            rows.ReturnReleased(frame);
            for (uint32 index = 0; index < releases; ++index) {
                const usize at = random.NextUInt32() % live.Size();
                rows.Release(live[at], frame);
                model.Set(live[at], frame + FrameSlots);
                REQUIRE(live.TryRemoveAt(at));
            }

            for (uint32 index = 0; index < takes; ++index) {
                // 낱개와 긴 구간을 섞는다.
                const uint32 count =
                    random.NextUInt32() % 3 == 0 ? 1 + random.NextUInt32() % 60 : 1u;
                const uint32 expected = model.FirstFit(count, frame);
                same = same && rows.CanTake(count) == (expected != GpuRowRanges::None);
                const uint32 first = rows.Take(count);
                same = same && first == expected;
                if (first != GpuRowRanges::None) {
                    model.Set(ElementRange{first, count}, RowModel::Taken);
                    REQUIRE(live.TryPushBack(ElementRange{first, count}));
                    highWater = first + count > highWater ? first + count : highWater;
                }
            }

            uint32 held = 0;
            uint32 free = 0;
            for (const uint64 value : model.freeAt) {
                free += value <= frame ? 1u : 0u;
                held += value != RowModel::Taken && value > frame ? 1u : 0u;
            }

            same = same && rows.HeldCount() == held && rows.FreeCount() == free &&
                   rows.HighWater() == highWater;
        }

        CHECK(same);
    }
}

// 용량을 올리면 끝의 빈 구간이 이어서 커진다. 작은 값은 무시한다.
TEST(GpuRowRanges_CapacityGrowsAtTheEnd) {
    SystemAllocator allocator;
    GpuRowRanges rows(allocator, 10, FrameSlots);
    REQUIRE(rows.Reserve(4, 2));
    CHECK(rows.Take(6) == 0);
    CHECK(!rows.CanTake(8) && rows.Take(8) == GpuRowRanges::None);
    rows.RaiseCapacity(5);
    CHECK(rows.Capacity() == 10);
    rows.RaiseCapacity(14);
    CHECK(rows.Capacity() == 14 && rows.FreeCount() == 8);
    CHECK(rows.Take(8) == 6);
    CHECK(rows.HighWater() == 14 && !rows.CanTake(1));
}

// Reserve 뒤의 Take·Release·ReturnReleased는 할당하지 않는다.
TEST(GpuRowRanges_ReservedFrameDoesNotAllocate) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    GpuRowRanges rows(failing, 1000, FrameSlots);
    uint32 first[100] = {};
    REQUIRE(rows.Reserve(100, 0));
    for (uint32& row : first) {
        row = rows.Take(2);
    }

    REQUIRE(rows.Reserve(0, 50));
    failing.FailOnAttempt(1);
    for (uint32 index = 0; index < 100; index += 2) {
        rows.Release(ElementRange{first[index], 2}, 1);
    }

    failing.DisableFailure();
    REQUIRE(rows.Reserve(50, 0));
    failing.FailOnAttempt(1);
    rows.ReturnReleased(1 + FrameSlots);
    CHECK(rows.HeldCount() == 0 && rows.FreeCount() == 1000 - 100);
    bool reused = true;
    for (uint32 index = 0; index < 50; ++index) {
        reused = reused && rows.Take(2) == index * 4;
    }

    CHECK(reused);
    failing.DisableFailure();
}

// 한꺼번에 놓기는 하나씩 놓기와 같은 빈 구간을 만든다.
TEST(ElementRangeAllocator_FreeSortedMatchesFree) {
    SystemAllocator allocator;
    for (uint64 seed = 1; seed <= 30; ++seed) {
        RandomStream random(seed);
        ElementRangeAllocator together(allocator, 400);
        ElementRangeAllocator single(allocator, 400);
        Array<ElementRange> live(allocator);
        bool same = true;
        for (uint32 step = 0; step < 40; ++step) {
            for (uint32 index = 0; index < 8; ++index) {
                const uint32 count = 1 + random.NextUInt32() % 20;
                const auto left = together.Allocate(count);
                const auto right = single.Allocate(count);
                same = same && left.IsOk() == right.IsOk();
                if (left && right) {
                    same = same && left.Value() == right.Value();
                    REQUIRE(live.TryPushBack(ElementRange{left.Value(), count}));
                }
            }

            Array<ElementRange> freed(allocator);
            for (usize index = live.Size(); index > 0; --index) {
                if (random.NextUInt32() % 2 == 0) {
                    REQUIRE(freed.TryPushBack(live[index - 1]));
                    REQUIRE(live.TryRemoveAt(index - 1));
                }
            }

            for (const ElementRange& range : freed) {
                single.Free(range.first, range.count);
            }

            freed.Sort([](const ElementRange& left, const ElementRange& right) noexcept {
                return left.first > right.first;
            });
            REQUIRE(together.Reserve(0, freed.Size()));
            together.FreeSorted(freed.View());
            same = same && together.Size() == single.Size() &&
                   together.AllocatedCount() == single.AllocatedCount();
        }

        CHECK(same);
    }
}

TEST(ElementRangeList_MergesOverlapsAndNeighbours) {
    SystemAllocator allocator;
    Array<ElementRange> ranges(allocator);
    const ElementRange given[] = {{10, 5}, {0, 2},  {12, 1}, {15, 3},
                                  {2, 0},  {30, 1}, {30, 4}, {3, 1}};
    REQUIRE(ranges.TryAppend(Span<const ElementRange>(given, 8)));
    render::MergeElementRanges(ranges);
    REQUIRE(ranges.Size() == 4);
    CHECK((ranges[0] == ElementRange{0, 2}) && (ranges[1] == ElementRange{3, 1}));
    CHECK((ranges[2] == ElementRange{10, 8}) && (ranges[3] == ElementRange{30, 4}));
    ranges.Clear();
    render::MergeElementRanges(ranges);
    CHECK(ranges.IsEmpty());
}

} // namespace gpu_row_ranges_tests_file
