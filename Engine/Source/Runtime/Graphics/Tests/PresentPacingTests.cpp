#include <Base/InitializerList.h>
#include <Graphics/PresentPacing.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace present_pacing_tests_file {

using graphics::PresentPacing;

namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 FirstTime = 5 * Millisecond;

// 간격 하나로 평균이 찰 때까지 보낸다. 마지막 시각을 time에 남긴다.
uint64 Fill(PresentPacing& pacing, uint64& time, uint64 interval) noexcept {
    uint64 target = pacing.NextInterval(time, true);
    for (uint32 index = 0; index < PresentPacing::SampleCount; ++index) {
        time += interval;
        target = pacing.NextInterval(time, true);
    }

    return target;
}

uint64 Later(uint64 a, uint64 b) noexcept {
    return a > b ? a : b;
}

} // namespace

TEST(PresentPacing_SteadyIntervalIsHalvedWithAMargin) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    CHECK(Fill(pacing, time, 16 * Millisecond) == 8 * Millisecond - PresentPacing::SafetyMargin);
}

TEST(PresentPacing_PresentsAtOnceUntilTheAverageIsFull) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    // 첫 시각은 견줄 것이 없어 간격이 아니다.
    CHECK(pacing.NextInterval(time, true) == 0);
    for (uint32 index = 0; index + 1 < PresentPacing::SampleCount; ++index) {
        time += 10 * Millisecond;
        CHECK(pacing.NextInterval(time, true) == 0);
    }

    time += 10 * Millisecond;
    CHECK(pacing.NextInterval(time, true) == 5 * Millisecond - PresentPacing::SafetyMargin);
}

TEST(PresentPacing_JitterShortensTheInterval) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    uint64 target = pacing.NextInterval(time, true);
    // 평균 16 ms, 표준편차 4 ms다.
    for (uint32 index = 0; index < PresentPacing::SampleCount; ++index) {
        time += index % 2 == 0 ? 12 * Millisecond : 20 * Millisecond;
        target = pacing.NextInterval(time, true);
    }

    const uint64 expected = 8 * Millisecond - 4 * Millisecond / 10 - PresentPacing::SafetyMargin;
    // 제곱근과 소수 버림의 오차만 받는다.
    CHECK(target >= expected - 1 && target <= expected + 1);
}

TEST(PresentPacing_OldIntervalsLeaveTheAverage) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    Fill(pacing, time, 30 * Millisecond);
    // Fill의 첫 호출은 앞과 같은 시각이라 길이 0인 간격을 넣는다. 뒤의 열 개가 모두 밀어낸다.
    CHECK(Fill(pacing, time, 10 * Millisecond) == 5 * Millisecond - PresentPacing::SafetyMargin);
}

TEST(PresentPacing_AHitchClearsTheAverage) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    Fill(pacing, time, 16 * Millisecond);
    time += PresentPacing::LongestInterval;
    CHECK(pacing.NextInterval(time, true) > 0);
    time += PresentPacing::LongestInterval + 1;
    CHECK(pacing.NextInterval(time, true) == 0);
    for (uint32 index = 0; index + 1 < PresentPacing::SampleCount; ++index) {
        time += 16 * Millisecond;
        CHECK(pacing.NextInterval(time, true) == 0);
    }

    time += 16 * Millisecond;
    CHECK(pacing.NextInterval(time, true) == 8 * Millisecond - PresentPacing::SafetyMargin);
}

TEST(PresentPacing_AFrameWithoutAGeneratedOneClearsTheAverage) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    Fill(pacing, time, 16 * Millisecond);
    time += 16 * Millisecond;
    CHECK(pacing.NextInterval(time, false) == 0);
    time += 16 * Millisecond;
    CHECK(pacing.NextInterval(time, true) == 0);
}

TEST(PresentPacing_ShortIntervalsNeverGoBelowZero) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    // 평균의 절반이 여유보다 짧다.
    CHECK(Fill(pacing, time, PresentPacing::SafetyMargin) == 0);
    // 시각이 뒤로 가도 간격은 0이다.
    CHECK(pacing.NextInterval(FirstTime, true) == 0);
}

TEST(PresentPacing_ResetForgetsThePreviousTime) {
    PresentPacing pacing;
    uint64 time = FirstTime;
    Fill(pacing, time, 16 * Millisecond);
    pacing.Reset();
    time += 16 * Millisecond;
    CHECK(Fill(pacing, time, 20 * Millisecond) == 10 * Millisecond - PresentPacing::SafetyMargin);
}

TEST(PresentPacing_TargetsFollowThePreviousPresent) {
    PresentPacing pacing;
    CHECK(pacing.TargetTime() == 0);
    uint64 time = FirstTime;
    const uint64 interval = Fill(pacing, time, 16 * Millisecond);
    pacing.Presented(time);
    CHECK(pacing.TargetTime() == time + interval);
    pacing.Presented(time + interval);
    CHECK(pacing.TargetTime() == time + 2 * interval);
    // 바로 내보낼 프레임이다.
    CHECK(pacing.NextInterval(time + 16 * Millisecond, false) == 0);
    CHECK(pacing.TargetTime() == 0);
}

// 그리기 10 ms, 복사 0.15 ms, 쌍 둘로 도는 표시를 시각만으로 흉내 낸다. Present가 여유(0.1 ms)보다
// 오래 걸려도 표시가 그리기를 늦추지 않고, 두 표시의 사이는 간격 그대로다.
TEST(PresentPacing_SlowPresentsDoNotStretchTheFrame) {
    constexpr uint64 Render = 10 * Millisecond;
    constexpr uint64 Copy = 150'000;
    constexpr uint32 Frames = 600;
    constexpr uint32 Settled = 500;
    for (const uint64 presentCost : {30'000u, 150'000u, 500'000u, 2'000'000u}) {
        PresentPacing pacing;
        uint64 rendered = FirstTime;
        uint64 presenterFree = 0;
        // 마지막 두 쌍이 돌아온 시각이다. 앞의 것이 이번에 빌릴 쌍이다.
        uint64 returned[2] = {};
        uint64 settledTime = 0;
        uint64 lastTime = 0;
        bool even = true;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            rendered = Later(rendered, returned[0]) + Render;
            uint64 time = Later(presenterFree, rendered);
            const uint64 interval = pacing.NextInterval(time, true);
            uint64 starts[2] = {};
            for (uint64& start : starts) {
                time = Later(time + Copy, pacing.TargetTime());
                start = time;
                pacing.Presented(start);
                time += presentCost;
            }

            presenterFree = time;
            returned[0] = returned[1];
            returned[1] = time;
            lastTime = starts[1];
            if (frame == Settled) {
                settledTime = lastTime;
            }

            even = even && (frame < Settled || starts[1] - starts[0] == interval);
        }

        const uint64 period = (lastTime - settledTime) / (Frames - 1 - Settled);
        CHECK(period >= Render - Render / 100 && period <= Render + Render / 100);
        CHECK(even);
    }
}

} // namespace present_pacing_tests_file
