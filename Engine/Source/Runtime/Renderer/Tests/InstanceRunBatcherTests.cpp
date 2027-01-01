#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceRunBatcher.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 이어진 인스턴스의 구간을 묶음으로 나누는 시험이다(Docs/Design/VirtualShadows 14.3절). GPU가
// 묶음을 펴는 것은 Sandbox의 자기 시험이 본다.
using namespace rocks;
using namespace rocks::render;

namespace instance_run_batcher_tests_file {

using test::NFailAllocator;

// 인스턴스 하나다.
struct Drawn {
    uint32 row = 0;
    uint32 payload = 0;
    uint32 mask = 0;

    bool operator==(const Drawn&) const noexcept = default;
};

// 묶음의 모양을 확인하며 인스턴스를 넣은 차례로 편다. 모양이 틀리면 거짓이다.
bool Expand(const InstanceRunBatcher& batcher, Array<Drawn>& out) noexcept {
    usize next = 0;
    const Span<const uint32> batches = batcher.Batches();
    for (usize number = 0; number < batches.Size(); ++number) {
        const uint32 count = batches[number] & InstanceRun::CountMask;
        if (batches[number] >> InstanceRun::CountBits != next || count == 0 ||
            count > batcher.Runs().Size() - next) {
            return false;
        }

        uint32 filled = 0;
        for (const InstanceRun& run : batcher.Runs().Slice(next, count)) {
            if (run.Count() == 0 || run.Prefix() != filled) {
                return false;
            }

            for (uint32 index = 0; index < run.Count(); ++index) {
                if (!out.TryPushBack(Drawn{run.FirstRow() + index, run.Payload(), run.mask})) {
                    return false;
                }
            }

            filled += run.Count();
        }

        next += count;
        const bool last = number + 1 == batches.Size();
        if (filled > InstanceRun::BatchSize || (!last && filled != InstanceRun::BatchSize)) {
            return false;
        }
    }

    return next == batcher.Runs().Size();
}

// 편 것이 넣은 인스턴스와 차례까지 같고, 구간을 자르는 것은 묶음의 경계뿐이다.
TEST(InstanceRunBatcher_KeepsEveryInstance) {
    SystemAllocator allocator;
    InstanceRunBatcher batcher(allocator);
    Array<Drawn> expected(allocator);
    Array<Drawn> found(allocator);
    RandomStream random(1409);
    const uint32 edges[] = {1, 63, 64, 65, 127, 128, 129, 1000};
    for (uint32 round = 0; round < 200; ++round) {
        batcher.Clear();
        expected.Clear();
        found.Clear();
        const uint32 pieces = 1 + random.NextUInt32() % 40;
        for (uint32 piece = 0; piece < pieces; ++piece) {
            const uint32 choice = random.NextUInt32() % 16;
            const uint32 count = choice < 8 ? edges[choice] : 1 + random.NextUInt32() % 9;
            const uint32 first = random.NextUInt32() & 0xffffffu;
            const uint32 payload = random.NextUInt32() & InstanceRun::MaxPayload;
            const uint32 mask = random.NextUInt32();
            REQUIRE(batcher.Add(first, count, payload, mask));
            for (uint32 index = 0; index < count; ++index) {
                REQUIRE(expected.TryPushBack(Drawn{first + index, payload, mask}));
            }
        }

        REQUIRE(batcher.Finish() && Expand(batcher, found));
        REQUIRE(found.Size() == expected.Size());
        bool same = true;
        for (usize index = 0; index < found.Size(); ++index) {
            same = same && found[index] == expected[index];
        }

        CHECK(same);
        CHECK(batcher.Batches().Size() ==
              (expected.Size() + InstanceRun::BatchSize - 1) / InstanceRun::BatchSize);
        CHECK(batcher.Runs().Size() <= pieces + batcher.Batches().Size() - 1);
    }
}

// 자리의 mask는 이어진 곳마다 구간 하나가 된다.
TEST(InstanceRunBatcher_SplitsSlotsAtHoles) {
    SystemAllocator allocator;
    InstanceRunBatcher batcher(allocator);
    Array<Drawn> found(allocator);
    RandomStream random(77);
    const uint64 fixed[] = {0,
                            1,
                            uint64{1} << 63,
                            ~uint64{0},
                            ~uint64{0} << 1,
                            ~uint64{0} >> 1,
                            0x5555555555555555ull,
                            0x8000000000000001ull};
    for (uint32 round = 0; round < 300; ++round) {
        const uint64 wide = uint64{random.NextUInt32()} << 32 | random.NextUInt32();
        const uint64 slots = round < 8 ? fixed[round] : wide;
        // 앞이 어긋난 묶음에서 시작하는 것도 본다.
        const uint32 before = round % 3 == 0 ? 0u : random.NextUInt32() % 64;
        batcher.Clear();
        found.Clear();
        REQUIRE(batcher.Add(5000, before, 1, 2));
        REQUIRE(batcher.AddSlots(640, slots, 3, 4));
        REQUIRE(batcher.Finish() && Expand(batcher, found));
        const uint32 count = static_cast<uint32>(platform::PlatformMath::PopCount64(slots));
        REQUIRE(found.Size() == before + count);
        usize at = before;
        bool same = true;
        for (uint32 bit = 0; bit < 64; ++bit) {
            if ((slots >> bit & 1) != 0) {
                same = same && found[at++] == Drawn{640 + bit, 3, 4};
            }
        }

        CHECK(same);
        // 켜진 bit의 이어진 덩어리 수다. 묶음의 경계가 하나를 더 자를 수 있다.
        const uint32 pieces =
            static_cast<uint32>(platform::PlatformMath::PopCount64(slots & ~(slots << 1)));
        const usize extra = batcher.Runs().Size() - (before != 0 ? 1u : 0u) - pieces;
        CHECK(extra <= 1);
        CHECK(before != 0 || extra == 0);
    }
}

// 칸이나 한도를 넘으면 자르지 않고 실패하고, 비우면 다시 쓸 수 있다.
TEST(InstanceRunBatcher_RefusesWhatDoesNotFit) {
    SystemAllocator allocator;
    InstanceRunBatcher batcher(allocator, 2);
    const auto refused = [](const Result<void>& status) noexcept {
        return !status && status.Error() == ErrorCode::CapacityExceeded;
    };
    CHECK(batcher.Add(InstanceRun::MaxRow, 1, InstanceRun::MaxPayload, 0));
    CHECK(refused(batcher.Add(InstanceRun::MaxRow, 2, 0, 0)));
    CHECK(refused(batcher.Add(InstanceRun::MaxRow + 1, 1, 0, 0)));
    CHECK(refused(batcher.Add(0, 1, InstanceRun::MaxPayload + 1, 0)));
    CHECK(batcher.Add(7, 0, 0, 0) && batcher.Runs().Size() == 1);
    CHECK(batcher.Runs()[0].FirstRow() == InstanceRun::MaxRow &&
          batcher.Runs()[0].Payload() == InstanceRun::MaxPayload);

    // 묶음의 경계에서 잘린 것도 구간으로 센다.
    batcher.Clear();
    CHECK(batcher.Add(0, 128, 0, 0));
    CHECK(refused(batcher.Add(128, 1, 0, 0)));
    batcher.Clear();
    CHECK(batcher.Runs().IsEmpty() && batcher.Batches().IsEmpty());
    CHECK(batcher.Add(9, 2, 1, 1) && batcher.Finish());
    CHECK(batcher.Runs().Size() == 1 && batcher.Runs()[0].Prefix() == 0);
    CHECK(batcher.Batches().Size() == 1);
}

TEST(InstanceRunBatcher_ReportsFailedAllocations) {
    SystemAllocator memory;
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 50 && !finished; ++attempt) {
        NFailAllocator allocator(memory);
        InstanceRunBatcher batcher(allocator);
        const auto run = [&batcher]() noexcept -> Result<void> {
            batcher.Clear();
            for (uint32 index = 0; index < 20; ++index) {
                if (auto added = batcher.Add(index * 100, 30, index, 1); !added) {
                    return added;
                }
            }

            return batcher.Finish();
        };
        allocator.FailOnAttempt(attempt);
        const Result<void> status = run();
        allocator.DisableFailure();
        finished = status.IsOk();
        failures += finished ? 0u : 1u;
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        REQUIRE(run());
        CHECK(batcher.Batches().Size() == 10);
    }

    CHECK(finished && failures >= 2);
}

} // namespace instance_run_batcher_tests_file
