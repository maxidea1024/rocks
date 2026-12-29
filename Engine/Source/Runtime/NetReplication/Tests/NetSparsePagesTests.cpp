#include <NetReplication/NetSparsePages.h>

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 쓰는 자리만 갖는 표다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net::test::net_sparse_pages_tests_file {

namespace {

constexpr uint32 PerChunk = 32 * NetPageSlots;

struct Values {
    uint32 at[NetPageSlots]{};
};

using Table = NetSparsePages<Values>;

bool IsUnused(const Values& page) noexcept {
    uint32 any = 0;
    for (const uint32 value : page.at) {
        any |= value;
    }

    return any == 0;
}

void Release(Table& table) noexcept {
    table.ReleaseIdle([](const Values& page, uint32) noexcept { return IsUnused(page); });
}

bool Put(Table& table, uint32 index, uint32 value) noexcept {
    if (value == 0) {
        if (Values* page = table.Find(index); page != nullptr) {
            page->at[index % NetPageSlots] = 0;
            table.NoteIdle(index);
        }

        return true;
    }

    Values* page = table.TryTake(index);
    if (page == nullptr) {
        return false;
    }

    page->at[index % NetPageSlots] = value;
    return true;
}

uint32 Get(const Table& table, uint32 index) noexcept {
    return table.Read(index).at[index % NetPageSlots];
}

} // namespace

TEST(NetSparsePages_OnlyUsedSlotsHavePages) {
    Table table;
    REQUIRE(table.TryCover(1'000));
    const usize empty = table.MemoryBytes();
    CHECK((!table.Has(999) && table.Find(999) == nullptr && Get(table, 999) == 0));
    CHECK(&table.Read(0) == &table.Read(999));

    REQUIRE((Put(table, 999, 7) && Put(table, 0, 5) && Put(table, 7, 6)));
    CHECK((table.PageCount() == 2 && table.Has(1) && !table.Has(8) && table.Has(992)));
    CHECK((Get(table, 999) == 7 && Get(table, 0) == 5 && Get(table, 7) == 6));
    CHECK((Get(table, 1) == 0 && Get(table, 998) == 0 && table.MemoryBytes() > empty));

    uint32 seen = 0;
    table.VisitPages([&](const Values& page, uint32 first) noexcept {
        CHECK(((first == 0 && page.at[7] == 6) || (first == 992 && page.at[7] == 7)));
        ++seen;
    });
    CHECK(seen == 2);
}

// 이웃이 쓰는 page는 놓지 않는다. 적지 않은 것은 보지 않는다. 다시 잡은 것은 처음 값이다.
TEST(NetSparsePages_ReleasesOnlyNotedIdlePages) {
    Table table;
    REQUIRE(table.TryCover(64));
    table.NoteIdle(3); // page가 없다
    REQUIRE((Put(table, 3, 1) && Put(table, 4, 2) && Put(table, 40, 3)));
    REQUIRE(Put(table, 3, 0));
    Release(table);
    CHECK((table.PageCount() == 2 && Get(table, 4) == 2));

    REQUIRE(Put(table, 4, 0));
    table.Find(40)->at[0] = 0; // 적지 않았다
    CHECK(table.Has(4));       // ReleaseIdle 앞에는 그대로다
    Release(table);
    CHECK((table.PageCount() == 1 && !table.Has(4) && table.Has(40)));

    table.NoteIdle(40);
    table.ReleaseIdle([](const Values&, uint32 first) noexcept {
        CHECK(first == 40);
        return false;
    });
    CHECK(table.Has(40));
    table.ReleaseIdle([](const Values&, uint32) noexcept {
        CHECK(false); // 한 번 본 것은 다시 적어야 본다
        return true;
    });

    Values* page = table.TryTake(4);
    REQUIRE(page != nullptr);
    CHECK((IsUnused(*page) && table.PageCount() == 2));
}

// 놓을지는 부르는 쪽이 정하므로 값이 남은 page도 놓일 수 있다. 다시 잡으면 처음 값이다.
TEST(NetSparsePages_TakenAgainPagesAreBlank) {
    Table table;
    REQUIRE((table.TryCover(64) && Put(table, 3, 7) && Put(table, 40, 8)));
    table.NoteIdle(3);
    table.ReleaseIdle([](const Values&, uint32) noexcept { return true; });
    CHECK((!table.Has(3) && Get(table, 3) == 0 && Get(table, 40) == 8));
    const Values* page = table.TryTake(20);
    REQUIRE(page != nullptr);
    CHECK((IsUnused(*page) && Get(table, 40) == 8));
}

// 돌려준 묶음의 빈자리에 새 묶음이 들어온다. 그때 빈 page를 찾는 자리는 이미 그 뒤에 있다.
TEST(NetSparsePages_NewChunksFillTheHoles) {
    constexpr uint32 Chunks = 8;
    constexpr uint32 ChunkPages = PerChunk / NetPageSlots;
    Table table;
    REQUIRE(table.TryCover(PerChunk * Chunks * 2));
    const auto put = [&](uint32 page, uint32 value) noexcept {
        REQUIRE(Put(table, page * NetPageSlots, value));
    };
    for (uint32 page = 0; page < Chunks * ChunkPages; ++page) {
        put(page, page + 1);
    }

    // 묶음 2, 3, 4와, 6의 하나를 비운다. 여유로 하나(2)만 남고 3과 4의 자리가 빈다.
    const usize full = table.MemoryBytes();
    for (uint32 page = 2 * ChunkPages; page < 5 * ChunkPages; ++page) {
        put(page, 0);
    }

    put(6 * ChunkPages, 0);
    Release(table);
    CHECK(table.MemoryBytes() < full * 7 / 8);

    // 2를 채우고, 6의 하나를 채우고, 빈자리에 묶음을 새로 잡는다.
    const uint32 first = Chunks * ChunkPages;
    for (uint32 page = first; page < first + 3 * ChunkPages + 1; ++page) {
        put(page, page + 1);
    }

    CHECK((table.PageCount() == Chunks * ChunkPages && table.MemoryBytes() <= full));
    bool same = true;
    for (uint32 page = 0; page < first + 3 * ChunkPages + 1; ++page) {
        const bool isEmpty =
            (page >= 2 * ChunkPages && page < 5 * ChunkPages) || page == 6 * ChunkPages;
        same = same && Get(table, page * NetPageSlots) == (isEmpty ? 0 : page + 1);
    }

    CHECK(same);
}

// 늘어도 줄어도 남은 page의 주소와 값은 그대로다.
TEST(NetSparsePages_AddressesStay) {
    constexpr uint32 Slots = PerChunk * 40;
    Table table;
    REQUIRE((table.TryCover(NetPageSlots) && Put(table, 0, 9)));
    Values* first = table.Find(0);
    REQUIRE(table.TryCover(Slots));
    for (uint32 index = NetPageSlots; index < Slots; index += NetPageSlots) {
        REQUIRE(Put(table, index, index));
    }

    Values* last = table.Find(Slots - 1);
    for (uint32 index = NetPageSlots; index < Slots - NetPageSlots; index += NetPageSlots) {
        REQUIRE(Put(table, index, 0));
    }

    const usize full = table.MemoryBytes();
    Release(table);
    CHECK((table.PageCount() == 2 && table.MemoryBytes() < full / 4));
    CHECK((table.Find(0) == first && table.Find(Slots - 1) == last));
    CHECK((first->at[0] == 9 && last->at[0] == Slots - NetPageSlots));
}

// 쓰는 수가 여유 안에서 오르내리면 할당하지 않는다.
TEST(NetSparsePages_SmallSwingsDoNotAllocate) {
    SystemAllocator system;
    rocks::test::NFailAllocator counted(system);
    const ScopedNetAllocatorOverride scope(counted);
    Table table;
    REQUIRE((table.TryCover(PerChunk * 64) && table.TryReserve() && table.TryReserve()));
    CHECK(counted.Attempts() <= 5);
    const auto fill = [&](uint32 pages, uint32 value) noexcept {
        for (uint32 page = 0; page < pages; ++page) {
            REQUIRE(Put(table, page * NetPageSlots, page < pages / 2 ? 1 : value));
        }
    };
    constexpr uint32 Most = 40 * 32;
    fill(Most, 1);
    const uint64 before = counted.Attempts();
    for (uint32 turn = 0; turn < 20; ++turn) {
        for (uint32 page = Most - 200; page < Most; ++page) {
            REQUIRE(Put(table, page * NetPageSlots, turn % 2));
        }

        Release(table);
    }

    CHECK(counted.Attempts() == before);
    CHECK(table.PageCount() == Most);
}

// 실패한 할당은 표를 바꾸지 않고, 다시 하면 된다.
TEST(NetSparsePages_FailedAllocationsChangeNothing) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    for (uint64 attempt = 1; attempt < 64; ++attempt) {
        Table table;
        failing.FailOnAttempt(attempt);
        uint32 failures = table.TryCover(PerChunk * 20) ? 0 : 1;
        if (failures != 0) {
            CHECK(table.TryCover(PerChunk * 20));
        }

        for (uint32 page = 0; page < 20 * 32; ++page) {
            const uint32 index = page * NetPageSlots;
            if (!Put(table, index, page + 1)) {
                ++failures;
                CHECK((!table.Has(index) && table.PageCount() == page));
                CHECK(Put(table, index, page + 1));
            }
        }

        const bool isDone = failing.Attempts() < attempt;
        failing.DisableFailure();
        bool same = table.PageCount() == 20 * 32;
        for (uint32 page = 0; page < 20 * 32; ++page) {
            same = same && Get(table, page * NetPageSlots) == page + 1;
        }

        CHECK((same && failures <= 1));
        if (isDone) {
            CHECK(failures == 0);
            return;
        }
    }

    CHECK(false); // 끝까지 가 본 적이 없다
}

// 모든 자리를 갖는 보통 배열과 견준다.
TEST(NetSparsePages_RandomAgainstAnArray) {
    for (uint32 seed = 1; seed <= 30; ++seed) {
        RandomStream random(seed, 1);
        Table table;
        Array<uint32> model(NetAllocator());
        const uint32 most = seed % 3 == 0 ? 300 : 20'000;
        uint32 slots = 0;
        bool same = true;
        for (uint32 turn = 0; turn < 200 && same; ++turn) {
            if (turn % 20 == 0) {
                slots = math::Min(slots + random.NextUInt32Below(most / 4) + 1, most);
                REQUIRE((table.TryCover(slots) && model.TryResize(slots)));
            }

            // 차고 비는 때가 번갈아 온다.
            const uint32 fills = turn / 25 % 2 == 0 ? 3 : 1;
            for (uint32 step = 0; step < 100; ++step) {
                const uint32 index = random.NextUInt32Below(slots);
                const uint32 value = random.NextUInt32Below(4) < fills ? turn + 1 : 0;
                same = Put(table, index, value) && same;
                model[index] = value;
            }

            if (random.NextUInt32Below(3) == 0) {
                Release(table);
                uint32 pages = 0;
                for (uint32 first = 0; first < slots; first += NetPageSlots) {
                    bool isUsed = false;
                    for (uint32 at = first; at < math::Min(first + NetPageSlots, slots); ++at) {
                        isUsed = isUsed || model[at] != 0;
                    }

                    same = same && table.Has(first) == isUsed;
                    pages += isUsed ? 1 : 0;
                }

                same = same && table.PageCount() == pages;
            }

            for (uint32 index = 0; index < slots; ++index) {
                same = same && Get(table, index) == model[index];
            }
        }

        CHECK(same);
        if (!same) {
            return;
        }
    }
}

} // namespace rocks::net::test::net_sparse_pages_tests_file
