#include "../Private/ChannelEmitterSpawns.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 채널 읽기 포트 이미터 생성 표 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절 — UE FNDIDataChannelRead_EmitterSpawnInfo·PostStageTick
// 칸 표·GetNDCSpawnData): 처음 값(PUD590), 최종 수(자름·NaN·음수·상한), 합친 항목과 원소마다 항목,
// UE 칸 표 차례, 자른 실제 수, 65536개 이상 원소의 원소 안 번호(PUD601), 범위 밖.
namespace rocks::engine_plume_channel_spawn_table_test {

namespace {

Allocator& TableAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// counts(수, 배율 1)로 채운 표다.
ChannelEmitterSpawns Table(std::initializer_list<uint32> counts) noexcept {
    ChannelEmitterSpawns table(TableAllocator());
    if (!table.Reset(counts.size())) {
        return table; // 빈 표 — 시험의 크기 검사가 실패한다
    }

    usize index = 0;
    for (const uint32 count : counts) {
        table.Counts()[index++].count = count;
    }

    return table;
}

struct Lookup {
    int32 element = -1;
    int32 spawnIndex = -1;
    int32 spawnCount = -1;
};

bool Is(const ChannelSpawnLookup& found, Lookup expected) noexcept {
    return found.element == expected.element && found.spawnIndex == expected.spawnIndex &&
           found.spawnCount == expected.spawnCount;
}

// exec 0부터 차례로 expected와 같고 그 뒤는 −1 셋인가.
bool Sequence(const ChannelEmitterSpawns& table, std::initializer_list<Lookup> expected) noexcept {
    int32 exec = 0;
    for (const Lookup& lookup : expected) {
        if (!Is(table.Find(exec++), lookup)) {
            return false;
        }
    }

    return Is(table.Find(exec), Lookup{}) && Is(table.Find(-1), Lookup{});
}

} // namespace

// Reset은 원소마다 수 0·배율 1이다(PUD590 — UE ScaleSpawnCount의 SetNumZeroed는 배율 0).
TEST(EnginePlumeChannelSpawnTable_ResetDefaults) {
    ChannelEmitterSpawns table(TableAllocator());
    REQUIRE(table.Reset(3).IsOk());
    REQUIRE(table.Counts().Size() == 3);
    for (const ChannelSpawnCount& count : table.Counts()) {
        CHECK(count.count == 0);
        CHECK(count.scale == 1.0f);
    }

    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(false, 4, entries).IsOk());
    CHECK(entries.IsEmpty());
    CHECK(Is(table.Find(0), Lookup{}));
}

// 최종 수 = 수 × 배율을 자름(UE Get): 3 × 2.5 = 7, NaN·음수 배율 0, int32 최대에서 멈춘다.
TEST(EnginePlumeChannelSpawnTable_FinalCount) {
    ChannelEmitterSpawns table = Table({3, 3, 3, 4000000000u});
    table.Counts()[0].scale = 2.5f;
    table.Counts()[1].scale = platform::PlatformMath::QuietNaN<float>();
    table.Counts()[2].scale = -1.0f;
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(true, 9, entries).IsOk());
    CHECK(table.Final(0) == 7);
    CHECK(table.Final(1) == 0);
    CHECK(table.Final(2) == 0);
    CHECK(table.Final(3) == static_cast<uint32>(NumericLimits<int32>::Max()));
    CHECK(table.Final(4) == 0);
    REQUIRE(entries.Size() == 2);
    CHECK(entries[0].source == 9);
    CHECK(entries[0].element == 0);
    CHECK(entries[0].count == 7);
    CHECK(entries[0].spawnGroup == 0);
    CHECK(entries[1].element == 3);
    CHECK(entries[1].spawnGroup == 3);
    CHECK(entries[1].count == NumericLimits<int32>::Max());
}

// 합친 항목: 수 합(spawn group 0), 합은 int32 최대에서 멈춘다.
TEST(EnginePlumeChannelSpawnTable_CombinedEntry) {
    ChannelEmitterSpawns table = Table({2, 0, 5});
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(false, 1, entries).IsOk());
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].source == 1);
    CHECK(entries[0].element == -1);
    CHECK(entries[0].count == 7);
    CHECK(entries[0].spawnGroup == 0);

    ChannelEmitterSpawns big = Table({2000000000u, 2000000000u});
    entries.Clear();
    REQUIRE(big.Finish(false, 1, entries).IsOk());
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].count == NumericLimits<int32>::Max());
}

// UE 칸 표 차례: 큰 칸(4)부터 원소 차례, 원소 안 번호는 앞 칸에서 그 원소가 만든 수 + 칸 안 번호다.
// 2·0·5 → 4칸 원소 2(0–3), 2칸 원소 0(0–1), 1칸 원소 2(4).
TEST(EnginePlumeChannelSpawnTable_UeBucketOrder) {
    ChannelEmitterSpawns table = Table({2, 0, 5});
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(false, 0, entries).IsOk());
    CHECK(Sequence(table, {{2, 0, 5}, {2, 1, 5}, {2, 2, 5}, {2, 3, 5}, {0, 0, 2}, {0, 1, 2},
                           {2, 4, 5}}));
    // 다시 만들어도(자르지 않은 수) 같다.
    table.BuildTable(7);
    CHECK(Sequence(table, {{2, 0, 5}, {2, 1, 5}, {2, 2, 5}, {2, 3, 5}, {0, 0, 2}, {0, 1, 2},
                           {2, 4, 5}}));
}

// 남은 자리로 잘리면 원소 차례로 앞 원소부터 채운 수로 표를 만든다: 3·4를 5로 → 3·2.
TEST(EnginePlumeChannelSpawnTable_TruncatedActual) {
    ChannelEmitterSpawns table = Table({3, 4});
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(false, 0, entries).IsOk());
    table.BuildTable(5);
    CHECK(Sequence(table, {{0, 0, 3}, {0, 1, 3}, {1, 0, 2}, {1, 1, 2}, {0, 2, 3}}));
    // 32768 → 32767은 칸이 15개로 는다(Finish가 잡은 자리 안).
    ChannelEmitterSpawns wide = Table({32768, 32768});
    entries.Clear();
    REQUIRE(wide.Finish(false, 0, entries).IsOk());
    wide.BuildTable(32767);
    CHECK(Is(wide.Find(0), Lookup{0, 0, 32767}));
    CHECK(Is(wide.Find(32766), Lookup{0, 32766, 32767}));
    CHECK(Is(wide.Find(32767), Lookup{}));
    wide.BuildTable(0);
    CHECK(Is(wide.Find(0), Lookup{}));
}

// 65536개 이상 원소: 32768 칸 여럿은 잇닿고 원소 안 번호를 이어 센다(PUD601 — UE는 둘째 칸부터
// 0으로 돌아감). 70000 = 2 × 32768 + 4096 + 256 + 64 + 32 + 16.
TEST(EnginePlumeChannelSpawnTable_LargeCountContinues) {
    ChannelEmitterSpawns table = Table({1, 70000});
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(false, 0, entries).IsOk());
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].count == 70001);
    CHECK(Is(table.Find(0), Lookup{1, 0, 70000}));
    CHECK(Is(table.Find(40000), Lookup{1, 40000, 70000}));
    CHECK(Is(table.Find(65535), Lookup{1, 65535, 70000}));
    CHECK(Is(table.Find(65536), Lookup{1, 65536, 70000}));
    CHECK(Is(table.Find(69999), Lookup{1, 69999, 70000}));
    // 원소 0의 하나는 1칸(가장 작은 칸)이고 원소 1의 16칸 뒤다.
    CHECK(Is(table.Find(70000), Lookup{0, 0, 1}));
    CHECK(Is(table.Find(70001), Lookup{}));
}

// 원소마다 항목이면 표를 만들지 않는다(GetNDCSpawnData는 실행의 원소로 답한다).
TEST(EnginePlumeChannelSpawnTable_PerElementHasNoTable) {
    ChannelEmitterSpawns table = Table({2, 5});
    Array<PlumePortSpawnEntry> entries(TableAllocator());
    REQUIRE(table.Finish(true, 0, entries).IsOk());
    REQUIRE(entries.Size() == 2);
    table.BuildTable(7);
    CHECK(Is(table.Find(0), Lookup{}));
}

} // namespace rocks::engine_plume_channel_spawn_table_test
