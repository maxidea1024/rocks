#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <StateTree/StateTreeRandomDuration.h>
#include <TestSupport/Test.h>

// 편차가 있는 시간 값 시험이다(Docs/Design/StateTree 9.11절, SR3b): 단위와 범위, 뽑은 값.
namespace rocks::test {

namespace state_tree_random_duration_tests_file {

namespace {

constexpr uint64 Seed = 0x5352336200000001ull;

StateTreeRandomDuration Make(float seconds, float variance = 0.0f) noexcept {
    StateTreeRandomDuration value;
    value.Set(seconds, variance);
    return value;
}

} // namespace

// 0.01초 단위로 반올림하고 양 끝값을 담는다.
TEST(StateTreeRandomDuration_Units) {
    CHECK(StateTreeRandomDuration{}.IsEmpty());
    CHECK(Make(0.0f).IsEmpty());
    CHECK(Make(0.004f).IsEmpty());
    CHECK(Make(0.005f).duration == 1);
    CHECK(Make(0.006f) == Make(0.01f) && Make(0.006f).duration == 1);
    CHECK(Make(1.5f).duration == 150 && Make(1.5f).variance == 0);
    CHECK(!Make(0.0f, 0.01f).IsEmpty());
    CHECK(Make(StateTreeRandomDuration::MaxSeconds).duration == 65535);
    CHECK(Make(0.0f, StateTreeRandomDuration::MaxSeconds).variance == 65535);
}

TEST(StateTreeRandomDuration_CanHold) {
    const float infinity = platform::BitCast<float>(0x7f800000u);
    const float notANumber = platform::BitCast<float>(0x7fc00000u);
    for (const float seconds : {0.0f, 0.001f, 25.0f, StateTreeRandomDuration::MaxSeconds}) {
        CHECK(StateTreeRandomDuration::CanHold(seconds));
    }

    for (const float seconds : {-0.001f, 655.36f, infinity, -infinity, notANumber}) {
        CHECK(!StateTreeRandomDuration::CanHold(seconds));
    }
}

// 뽑은 값은 [max(0, 시간 − 편차), 시간 + 편차]의 단위 값이고 양 끝이 모두 나온다.
TEST(StateTreeRandomDuration_DrawRange) {
    struct Case {
        StateTreeRandomDuration value;
        int32 minimum;
        int32 maximum;
    };

    RandomStream random(Seed);
    for (const Case& item : {Case{Make(0.05f, 0.02f), 3, 7}, Case{Make(0.01f, 0.03f), 0, 4},
                             Case{Make(0.05f), 5, 5}}) {
        bool seen[8] = {};
        for (uint32 count = 0; count < 200; ++count) {
            const float seconds = item.value.Draw(random);
            const int32 units =
                static_cast<int32>(seconds * StateTreeRandomDuration::UnitsPerSecond + 0.5f);
            REQUIRE(units >= item.minimum && units <= item.maximum);
            seen[units] = true;
        }

        for (int32 units = item.minimum; units <= item.maximum; ++units) {
            CHECK(seen[units]);
        }
    }

    const StateTreeRandomDuration longest =
        Make(StateTreeRandomDuration::MaxSeconds, StateTreeRandomDuration::MaxSeconds);
    for (uint32 count = 0; count < 200; ++count) {
        const float seconds = longest.Draw(random);
        CHECK(seconds >= 0.0f && seconds <= 2.0f * StateTreeRandomDuration::MaxSeconds);
    }
}

// 편차가 0이어도 NextInt32InRange를 한 번 부른다(폭이 1이면 거절이 없어 출력 하나만 쓴다).
TEST(StateTreeRandomDuration_DrawConsumesOnce) {
    RandomStream fixed(Seed);
    RandomStream expected(Seed);
    CHECK(Make(1.5f).Draw(fixed) == 1.5f);
    static_cast<void>(expected.NextUInt32());
    CHECK(fixed.GetState() == expected.GetState());
}

} // namespace state_tree_random_duration_tests_file

} // namespace rocks::test
