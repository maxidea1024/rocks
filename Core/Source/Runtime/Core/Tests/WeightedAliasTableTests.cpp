// math::WeightedAliasTable 시험이다(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md,
// 시험 목록 9.20.13절): UE 식을 옮긴 Python 기준값과 bit 비교, 빈 표, Pick 경계, 분포, 잘못된
// 가중치, 할당 실패, Assign 손상 꼴.
#include "WeightedAliasTableGoldens.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::weighted_alias_table_tests_file {

namespace {

namespace golden = weighted_alias_table_goldens;

// 기준값 가운데 가중치 2, 0, 1, 3 경우다(Pick 경계 시험 — 칸 0의 확률 1/3, alias 3).
constexpr usize BoundaryCase = 2;
// 기준값 가운데 원소가 가장 많은 경우다(분포·Assign 시험).
constexpr usize WideCase = 6;
// 분포 시험 격자다: r0은 칸마다 같은 수, r1은 칸 안에서 고르게 떨어진다.
constexpr uint32 GridSide = 1024;
// 1보다 작은 가장 큰 float다(Pick 경계).
constexpr uint32 BelowOneBits = 0x3F7FFFFFu;
// 양의 무한과 quiet NaN의 float 비트다.
constexpr uint32 InfinityBits = 0x7F800000u;
constexpr uint32 NaNBits = 0x7FC00000u;

float FromBits(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

uint32 BitsOf(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 기준값 한 경우의 가중치다(할당 없음 — 할당 실패 시험이 표의 할당만 센다).
struct CaseWeights {
    float values[golden::MaxCount] = {};
    uint32 count = 0;

    Span<const float> View() const noexcept {
        return Span<const float>(values, count);
    }

    float operator[](usize index) const noexcept {
        return values[index];
    }
};

CaseWeights WeightsOf(const golden::AliasCase& entry) noexcept {
    CaseWeights weights;
    weights.count = entry.count;
    for (uint32 index = 0; index < entry.count; ++index) {
        weights.values[index] = FromBits(entry.weights[index]);
    }

    return weights;
}

// 표가 기준값과 bit 단위로 같은가.
bool MatchesCase(const math::WeightedAliasTable& table, const golden::AliasCase& entry) noexcept {
    if (table.Count() != static_cast<int32>(entry.count) ||
        BitsOf(table.TotalWeight()) != entry.total) {
        return false;
    }

    for (uint32 index = 0; index < entry.count; ++index) {
        if (BitsOf(table.Probabilities()[index]) != entry.probabilities[index] ||
            table.Aliases()[index] != entry.aliases[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(WeightedAliasTable_MatchesUe) {
    // 하나·모두 0(균등)·하나만 0·큰 차이·같은 값·섞인 값·여덟 개가 UE 식과 bit로 같다.
    SystemAllocator allocator;
    for (const golden::AliasCase& entry : golden::Cases) {
        math::WeightedAliasTable table(allocator);
        const CaseWeights weights = WeightsOf(entry);
        REQUIRE(static_cast<bool>(table.Build(weights.View())));
        CHECK(MatchesCase(table, entry));
    }
}

TEST(WeightedAliasTable_Empty) {
    // 가중치가 없으면 빈 표이고 Pick은 −1, 합은 0이다. 다시 만들면 앞 표를 버린다.
    SystemAllocator allocator;
    math::WeightedAliasTable table(allocator);
    CHECK(table.Count() == 0);
    CHECK(table.Pick(0.5f, 0.5f) == -1);
    const CaseWeights weights = WeightsOf(golden::Cases[BoundaryCase]);
    REQUIRE(static_cast<bool>(table.Build(weights.View())));
    REQUIRE(static_cast<bool>(table.Build(Span<const float>())));
    CHECK(table.Count() == 0);
    CHECK(table.TotalWeight() == 0.0f);
    CHECK(table.Pick(0.0f, 0.0f) == -1);
    CHECK(math::PickWeightedAlias(Span<const float>(), Span<const int32>(), 0.5f, 0.5f) == -1);
}

TEST(WeightedAliasTable_PickBoundaries) {
    // 가중치 2, 0, 1, 3: 칸 0은 확률 1/3로 원소 0, 아니면 alias 3이다.
    SystemAllocator allocator;
    const golden::AliasCase& entry = golden::Cases[BoundaryCase];
    math::WeightedAliasTable table(allocator);
    const CaseWeights weights = WeightsOf(entry);
    REQUIRE(static_cast<bool>(table.Build(weights.View())));
    const float first = FromBits(entry.probabilities[0]);
    CHECK(table.Pick(0.0f, 0.0f) == 0);
    // r1이 확률과 같으면 alias다(UE R1 < Prob).
    CHECK(table.Pick(0.0f, first) == entry.aliases[0]);
    // 칸 1은 확률 0이라 늘 alias다.
    CHECK(table.Pick(0.25f, 0.0f) == entry.aliases[1]);
    // r0이 1 바로 아래면 마지막 칸, 1·범위 밖은 마지막 칸으로, 음수·NaN은 칸 0으로 자른다.
    const int32 last = static_cast<int32>(entry.count) - 1;
    CHECK(table.Pick(FromBits(BelowOneBits), 0.0f) == last);
    CHECK(table.Pick(1.0f, 0.0f) == last);
    CHECK(table.Pick(FromBits(InfinityBits), 0.0f) == last);
    CHECK(table.Pick(-0.5f, 0.0f) == 0);
    CHECK(table.Pick(FromBits(NaNBits), 0.0f) == 0);
}

TEST(WeightedAliasTable_Distribution) {
    // 격자 r0·r1로 뽑은 빈도가 가중치 / 합에 격자 간격 안으로 맞는다.
    SystemAllocator allocator;
    const golden::AliasCase& entry = golden::Cases[WideCase];
    math::WeightedAliasTable table(allocator);
    const CaseWeights weights = WeightsOf(entry);
    REQUIRE(static_cast<bool>(table.Build(weights.View())));
    uint32 counts[golden::MaxCount] = {};
    for (uint32 row = 0; row < GridSide; ++row) {
        for (uint32 column = 0; column < GridSide; ++column) {
            const float r0 = (static_cast<float>(row) + 0.5f) / static_cast<float>(GridSide);
            const float r1 = (static_cast<float>(column) + 0.5f) / static_cast<float>(GridSide);
            const int32 picked = table.Pick(r0, r1);
            REQUIRE(picked >= 0 && picked < table.Count());
            ++counts[picked];
        }
    }

    const double samples = static_cast<double>(GridSide) * GridSide;
    const double tolerance = static_cast<double>(entry.count) / GridSide;
    for (uint32 index = 0; index < entry.count; ++index) {
        const double expected =
            static_cast<double>(weights[index]) / static_cast<double>(table.TotalWeight());
        const double measured = static_cast<double>(counts[index]) / samples;
        CHECK(measured - expected <= tolerance && expected - measured <= tolerance);
    }
}

TEST(WeightedAliasTable_RejectsWeights) {
    // 음수·NaN·무한 가중치는 InvalidArgument이고 앞 표가 그대로다.
    SystemAllocator allocator;
    const golden::AliasCase& entry = golden::Cases[BoundaryCase];
    math::WeightedAliasTable table(allocator);
    const CaseWeights weights = WeightsOf(entry);
    REQUIRE(static_cast<bool>(table.Build(weights.View())));
    for (const float bad : {-1.0f, -0.0001f, FromBits(NaNBits), FromBits(InfinityBits)}) {
        const float rejected[] = {1.0f, bad, 2.0f};
        auto built = table.Build(Span<const float>(rejected));
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
        CHECK(MatchesCase(table, entry));
    }

    // 가중치는 유한해도 합이 넘치면 거절한다.
    const float overflow[] = {3.0e38f, 3.0e38f};
    auto overflowed = table.Build(Span<const float>(overflow));
    CHECK(!overflowed && overflowed.Error() == ErrorCode::InvalidArgument);
    CHECK(MatchesCase(table, entry));
}

TEST(WeightedAliasTable_SubnormalTotal) {
    // 합이 subnormal이어도 float 나눗셈이 무한이 되지 않고 비율대로 나눈다(가중치 1:3 표와 같은
    // 확률·alias).
    SystemAllocator allocator;
    math::WeightedAliasTable tiny(allocator);
    const float tinyWeights[] = {FromBits(1u), FromBits(3u)};
    REQUIRE(static_cast<bool>(tiny.Build(Span<const float>(tinyWeights))));
    math::WeightedAliasTable plain(allocator);
    const float plainWeights[] = {1.0f, 3.0f};
    REQUIRE(static_cast<bool>(plain.Build(Span<const float>(plainWeights))));
    REQUIRE(tiny.Count() == 2);
    CHECK(BitsOf(tiny.TotalWeight()) == 4u);
    for (int32 index = 0; index < 2; ++index) {
        CHECK(BitsOf(tiny.Probabilities()[index]) == BitsOf(plain.Probabilities()[index]));
        CHECK(tiny.Aliases()[index] == plain.Aliases()[index]);
        CHECK(math::IsFinite(tiny.Probabilities()[index]));
    }

    CHECK(tiny.Pick(0.0f, 0.1f) == plain.Pick(0.0f, 0.1f));
    CHECK(tiny.Pick(0.0f, 0.9f) == plain.Pick(0.0f, 0.9f));
}

TEST(WeightedAliasTable_AllocationFailure) {
    // 할당마다 실패시키면 OutOfMemory이고 앞 표가 그대로다.
    SystemAllocator backing;
    NFailAllocator allocator(backing);
    const golden::AliasCase& previous = golden::Cases[BoundaryCase];
    const golden::AliasCase& entry = golden::Cases[WideCase];
    const CaseWeights previousWeights = WeightsOf(previous);
    const CaseWeights weights = WeightsOf(entry);
    math::WeightedAliasTable table(allocator);
    // 실패시킬 차례와 같은 앞 상태(앞 표가 있는 표)에서 둘째 Build만 센다.
    REQUIRE(static_cast<bool>(table.Build(previousWeights.View())));
    allocator.DisableFailure();
    REQUIRE(static_cast<bool>(table.Build(weights.View())));
    const uint64 attempts = allocator.Attempts();
    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        allocator.DisableFailure();
        REQUIRE(static_cast<bool>(table.Build(previousWeights.View())));
        allocator.FailOnAttempt(attempt);
        auto built = table.Build(weights.View());
        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        CHECK(MatchesCase(table, previous));
    }
}

TEST(WeightedAliasTable_Assign) {
    // 저장한 값을 그대로 넣으면 같은 표이고 같은 원소를 뽑는다. 길이가 다름, alias 범위 밖, 확률
    // [0, 1] 밖, 합이 음수·NaN·무한이면 CorruptData이고 앞 표가 그대로다.
    SystemAllocator allocator;
    const golden::AliasCase& entry = golden::Cases[WideCase];
    math::WeightedAliasTable built(allocator);
    const CaseWeights weights = WeightsOf(entry);
    REQUIRE(static_cast<bool>(built.Build(weights.View())));
    math::WeightedAliasTable stored(allocator);
    REQUIRE(static_cast<bool>(
        stored.Assign(built.Probabilities(), built.Aliases(), built.TotalWeight())));
    CHECK(MatchesCase(stored, entry));
    for (uint32 step = 0; step < GridSide; ++step) {
        const float r = (static_cast<float>(step) + 0.5f) / static_cast<float>(GridSide);
        CHECK(stored.Pick(r, 1.0f - r) == built.Pick(r, 1.0f - r));
        // 저장 값을 표 객체 없이 읽어도 같다(메시 면적 표의 읽기 길).
        CHECK(math::PickWeightedAlias(built.Probabilities(), built.Aliases(), r, 1.0f - r) ==
              built.Pick(r, 1.0f - r));
    }

    const Span<const float> probabilities = built.Probabilities();
    const Span<const int32> aliases = built.Aliases();
    auto shorter = stored.Assign(probabilities.Slice(0, probabilities.Size() - 1), aliases, 1.0f);
    CHECK(!shorter && shorter.Error() == ErrorCode::CorruptData);
    CHECK(MatchesCase(stored, entry));
    for (const int32 bad : {-1, static_cast<int32>(entry.count)}) {
        Array<int32> broken(allocator);
        REQUIRE(static_cast<bool>(broken.TryAppend(aliases)));
        broken[0] = bad;
        auto assigned = stored.Assign(probabilities, broken.View(), 1.0f);
        CHECK(!assigned && assigned.Error() == ErrorCode::CorruptData);
        CHECK(MatchesCase(stored, entry));
    }

    for (const float bad : {-0.5f, 1.5f, FromBits(NaNBits)}) {
        Array<float> broken(allocator);
        REQUIRE(static_cast<bool>(broken.TryAppend(probabilities)));
        broken[0] = bad;
        auto assigned = stored.Assign(broken.View(), aliases, 1.0f);
        CHECK(!assigned && assigned.Error() == ErrorCode::CorruptData);
        CHECK(MatchesCase(stored, entry));
    }

    for (const float bad : {-1.0f, FromBits(NaNBits), FromBits(InfinityBits)}) {
        auto assigned = stored.Assign(probabilities, aliases, bad);
        CHECK(!assigned && assigned.Error() == ErrorCode::CorruptData);
        CHECK(MatchesCase(stored, entry));
    }

    // 옮긴 표도 같은 값이다.
    const math::WeightedAliasTable moved(Move(stored));
    CHECK(MatchesCase(moved, entry));
}

} // namespace rocks::test::weighted_alias_table_tests_file
