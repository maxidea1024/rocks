#include <Core/Memory/SystemAllocator.h>
#include <Graphics/SamplerTableCache.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace sampler_table_cache_tests_file {

using namespace rocks::graphics;

namespace {

Span<const uint32> List(const uint32* samplers, usize count) noexcept {
    return Span<const uint32>(samplers, count);
}

} // namespace

TEST(SamplerTableCache_FindsAlternatingTables) {
    SystemAllocator allocator;
    SamplerTableCache tables(allocator);
    const uint32 first[] = {3, 7};
    const uint32 second[] = {7, 3};
    CHECK(tables.Find(List(first, 2)) == nullptr);
    tables.Remember(List(first, 2), 100);
    CHECK(tables.Find(List(second, 2)) == nullptr);
    tables.Remember(List(second, 2), 200);

    // 번갈아 찾아도 새 table이 필요 없다. 순서와 칸 수가 다르면 다른 table이다.
    for (uint32 draw = 0; draw < 1000; ++draw) {
        const bool even = draw % 2 == 0;
        const uint64* const found = tables.Find(List(even ? first : second, 2));
        REQUIRE(found != nullptr);
        CHECK(*found == (even ? 100u : 200u));
    }

    CHECK(tables.Count() == 2);
    CHECK(tables.Find(List(first, 1)) == nullptr);
    tables.Remember(List(first, 1), 300);
    CHECK(*tables.Find(List(first, 1)) == 300);
    CHECK(*tables.Find(List(first, 2)) == 100);
}

TEST(SamplerTableCache_ForgetsWithTheRecording) {
    SystemAllocator allocator;
    SamplerTableCache tables(allocator);
    const uint32 samplers[] = {1, 2, 3};
    tables.Clear();
    tables.Remember(List(samplers, 3), 40);
    tables.Clear();
    CHECK(tables.Count() == 0);
    CHECK(tables.Find(List(samplers, 3)) == nullptr);
    tables.Remember(List(samplers, 3), 41);
    tables.Remember(List(samplers, 3), 42);
    CHECK(tables.Count() == 1);
    CHECK(*tables.Find(List(samplers, 3)) == 42);
}

TEST(SamplerTableCache_IgnoresListsOutsideTheLimits) {
    SystemAllocator allocator;
    SamplerTableCache tables(allocator);
    uint32 samplers[MaxStageSamplers + 1] = {};
    tables.Remember(List(samplers, 0), 1);
    tables.Remember(List(samplers, MaxStageSamplers + 1), 1);
    CHECK(tables.Count() == 0);
    CHECK(tables.Find(List(samplers, MaxStageSamplers + 1)) == nullptr);

    // 가장 긴 목록은 마지막 칸까지 비교한다.
    tables.Remember(List(samplers, MaxStageSamplers), 5);
    samplers[MaxStageSamplers - 1] = 9;
    CHECK(tables.Find(List(samplers, MaxStageSamplers)) == nullptr);
    samplers[MaxStageSamplers - 1] = 0;
    CHECK(*tables.Find(List(samplers, MaxStageSamplers)) == 5);
}
} // namespace sampler_table_cache_tests_file
