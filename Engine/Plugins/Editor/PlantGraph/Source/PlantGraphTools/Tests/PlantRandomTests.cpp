// 성장의 난수 시험이다(Docs/Design/Foliage 16.3, 16.11절).
#include "../Private/Growth/PlantRandom.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

namespace rocks::test::plant_random_file {

using namespace plant;

// 저장된 그래프의 나무가 여기에 달렸다. 값이 바뀌면 시험이 아니라 바꾼 것을 되돌린다.
TEST(PlantRandom_ValuesAreFixed) {
    CHECK(PlantLineageKey(1, PlantRandomUse::SeedKey) == 0xff7d903429079597ull);
    CHECK(PlantLineageKey(1, PlantRandomUse::SideKey, 2) == 0xf4af3f27c8d27f0full);
    const PlantRandom random(7023);
    CHECK(random.Value(1, PlantRandomUse::TipChoice, 1) == 0.023788750171661377f);
    CHECK(random.Value(0xfedcba9876543210ull, PlantRandomUse::LeafFall, 0, 5) ==
          0.4783827066421509f);
    CHECK(PlantRandom(-1).Value(1, PlantRandomUse::Length) == 0.40127331018447876f);
}

TEST(PlantRandom_EachArgumentChangesTheValue) {
    const PlantRandom random(7023);
    const float value = random.Value(5, PlantRandomUse::TipChoice, 6, 1);
    CHECK(value == random.Value(5, PlantRandomUse::TipChoice, 6, 1));
    CHECK(value != random.Value(6, PlantRandomUse::TipChoice, 6, 1));
    CHECK(value != random.Value(5ull << 32, PlantRandomUse::TipChoice, 6, 1));
    CHECK(value != random.Value(5, PlantRandomUse::SideChoice, 6, 1));
    CHECK(value != random.Value(5, PlantRandomUse::TipChoice, 5, 1));
    CHECK(value != random.Value(5, PlantRandomUse::TipChoice, 1, 6));
    CHECK(value != PlantRandom(7024).Value(5, PlantRandomUse::TipChoice, 6, 1));
    // UE처럼 더하면 이웃한 눈의 앞 해와 같아진다.
    CHECK(random.Value(5, PlantRandomUse::TipChoice, 6) !=
          random.Value(6, PlantRandomUse::TipChoice, 5));
}

// 이웃한 키, 해, 몇 번째가 모두 고르게 퍼지고 서로 이어지지 않는다.
TEST(PlantRandom_NeighborsAreSpreadEvenly) {
    constexpr uint32 Count = 20000;
    const PlantRandom random(7023);
    for (uint32 along = 0; along < 3; ++along) {
        const auto value = [&](uint32 at) noexcept {
            return along == 0   ? random.Value(at + 1, PlantRandomUse::TipChoice, 1)
                   : along == 1 ? random.Value(77, PlantRandomUse::TipChoice, at)
                                : random.Value(77, PlantRandomUse::Length, 0, at);
        };
        uint32 bins[20] = {};
        double together = 0.0;
        for (uint32 at = 0; at < Count; ++at) {
            const float own = value(at);
            REQUIRE(own >= 0.0f && own < 1.0f);
            ++bins[static_cast<uint32>(own * 20.0f)];
            together +=
                (static_cast<double>(own) - 0.5) * (static_cast<double>(value(at + 1)) - 0.5);
        }

        for (const uint32 bin : bins) {
            // 평균 1000, 표준편차 31이다.
            CHECK(bin > 850 && bin < 1150);
        }

        // 이웃한 값의 상관 계수다. 표준편차가 0.007이다.
        CHECK(math::Abs(together / Count * 12.0) < 0.035);
    }
}

TEST(PlantRandom_CountKeepsItsRange) {
    const PlantRandom random(1);
    uint32 counts[8] = {};
    for (uint64 key = 1; key <= 4000; ++key) {
        const int32 picked = random.Count(key, PlantRandomUse::SideCount, 3, 6);
        REQUIRE(picked >= 3 && picked <= 6);
        ++counts[picked];
        CHECK(random.Count(key, PlantRandomUse::SideCount, 2, 2) == 2);
    }

    // 양 끝은 안쪽의 절반이다.
    CHECK(counts[3] > 560 && counts[3] < 780 && counts[6] > 560 && counts[6] < 780);
    CHECK(counts[4] > 1200 && counts[4] < 1470 && counts[5] > 1200 && counts[5] < 1470);
}

TEST(PlantRandom_LineageKeysDoNotMeet) {
    // 세 세대의 키가 모두 다르다.
    uint64 keys[1 + 30 + 900] = {PlantLineageKey(1, PlantRandomUse::SeedKey)};
    usize count = 1;
    for (usize parent = 0; parent < 31; ++parent) {
        for (const PlantRandomUse use :
             {PlantRandomUse::TipKey, PlantRandomUse::SideKey, PlantRandomUse::SplitKey}) {
            for (uint32 index = 0; index < 10; ++index) {
                if (count < 931) {
                    keys[count++] = PlantLineageKey(keys[parent], use, index);
                }
            }
        }
    }

    for (usize at = 0; at < count; ++at) {
        REQUIRE(keys[at] != 0);
        for (usize other = 0; other < at; ++other) {
            REQUIRE(keys[at] != keys[other]);
        }
    }
}

} // namespace rocks::test::plant_random_file
