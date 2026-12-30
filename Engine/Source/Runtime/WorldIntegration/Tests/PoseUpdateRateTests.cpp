#include "../Private/Components/PoseUpdateRate.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 화면 크기로 정하는 간격과 차례의 시험이다(Docs/Design/AnimationBudget 6.1, 6.2절). World를 쓰지
// 않는다.
namespace rocks::test {
namespace pose_update_rate_tests_file {

constexpr double Frame = 1.0 / 60.0;
constexpr float Tolerance = 1.0e-6f;

PoseUpdateRate::View Seen(float screenSize) noexcept {
    PoseUpdateRate::View view;
    view.isMeasured = true;
    view.isSeen = true;
    view.screenSize = screenSize;
    return view;
}

PoseUpdateRate::View Unseen() noexcept {
    PoseUpdateRate::View view;
    view.isMeasured = true;
    return view;
}

int32 IntervalOf(PoseUpdateRate& rate, const PoseUpdateRate::View& view,
                 const PoseUpdateRate::Overrides& overrides = {}) noexcept {
    (void)rate.Advance(Frame, view, 0, overrides);
    return rate.Interval();
}

int32 IntervalAt(float screenSize) noexcept {
    PoseUpdateRate rate;
    return IntervalOf(rate, Seen(screenSize));
}

TEST(PoseUpdateRate_ParameterRules) {
    using Parameters = PoseUpdateRateParameters;
    CHECK(Parameters{}.IsValid());
    const auto isValidWith = [](auto&& edit) noexcept {
        Parameters parameters;
        edit(parameters);
        return parameters.IsValid();
    };
    CHECK(isValidWith([](Parameters& p) noexcept { p.screenSizeCount = 0; }));
    CHECK(!isValidWith(
        [](Parameters& p) noexcept { p.screenSizeCount = Parameters::MaxScreenSizes + 1; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.screenSizes[1] = 1.5f; }));
    CHECK(isValidWith([](Parameters& p) noexcept { p.screenSizes[1] = p.screenSizes[0]; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.screenSizes[1] = -0.1f; }));
    CHECK(!isValidWith([](Parameters& p) noexcept {
        p.screenSizes[0] = platform::PlatformMath::Infinity<float>();
    }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.lodIntervalCount = 0; }));
    CHECK(!isValidWith(
        [](Parameters& p) noexcept { p.lodIntervalCount = Parameters::MaxLodIntervals + 1; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.lodIntervals[0] = 0; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.lodIntervalCount = 2; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.offScreenInterval = 0; }));
    CHECK(!isValidWith(
        [](Parameters& p) noexcept { p.offScreenInterval = Parameters::MaxInterval + 1; }));
    CHECK(!isValidWith([](Parameters& p) noexcept { p.maxInterpolatedInterval = 0; }));
}

// 문턱과 같은 크기는 그 문턱을 넘지 못한 것이다(UE).
TEST(PoseUpdateRate_ScreenSizeChoosesTheInterval) {
    CHECK(IntervalAt(1.0f) == 1 && IntervalAt(0.99f) == 1);
    CHECK(IntervalAt(0.98f) == 2 && IntervalAt(0.7f) == 2);
    CHECK(IntervalAt(0.69f) == 3 && IntervalAt(0.0f) == 3);

    PoseUpdateRate rate;
    rate.parameters.screenSizeCount = 0;
    CHECK(IntervalOf(rate, Seen(0.01f)) == 1);
}

TEST(PoseUpdateRate_LodChoosesTheInterval) {
    PoseUpdateRate rate;
    rate.parameters.usesLodIntervals = true;
    rate.parameters.lodIntervals[0] = 1;
    rate.parameters.lodIntervals[1] = 3;
    rate.parameters.lodIntervals[2] = 6;
    rate.parameters.lodIntervalCount = 3;
    const int32 expected[] = {1, 3, 6, 6, 6};
    for (int32 lod = 0; lod < 5; ++lod) {
        PoseUpdateRate::View view = Seen(0.01f);
        view.lod = lod;
        CHECK(IntervalOf(rate, view) == expected[lod]);
        CHECK(rate.Interpolates() == (lod == 1));
    }
}

// 화면 크기를 들은 적이 없으면 매번 계산한다. 그려지지 않으면 들은 적이 없어도 화면에 없다.
TEST(PoseUpdateRate_UnknownAndHiddenMeshes) {
    PoseUpdateRate rate;
    for (int32 frame = 0; frame < 100; ++frame) {
        const PoseUpdateStep step = rate.Advance(Frame, PoseUpdateRate::View{}, 7, {});
        CHECK(step.mode == PoseUpdateMode::EveryFrame && step.evaluatesPose);
    }

    PoseUpdateRate::View hidden;
    hidden.isDrawn = false;
    CHECK(IntervalOf(rate, hidden) == 4 && !rate.Interpolates());
    hidden = Seen(1.0f);
    hidden.isDrawn = false;
    CHECK(IntervalOf(rate, hidden) == 4);
}

// 화면에서 벗어나도 1초 동안은 마지막 크기를 쓴다. 돌아온 Tick에는 바로 계산하고 보간하지 않는다.
TEST(PoseUpdateRate_LeavesTheScreenAfterASecond) {
    constexpr double Quarter = 0.25;
    PoseUpdateRate rate;
    (void)rate.Advance(Quarter, Seen(0.8f), 0, {});
    CHECK(rate.Interval() == 2);
    for (int32 frame = 0; frame < 4; ++frame) {
        (void)rate.Advance(Quarter, Unseen(), 0, {});
        CHECK(rate.Interval() == 2);
    }

    PoseUpdateStep step;
    for (int32 frame = 0; frame < 6; ++frame) {
        step = rate.Advance(Quarter, Unseen(), 0, {});
        CHECK(rate.Interval() == 4 && step.mode == PoseUpdateMode::Hold);
    }

    // 계산할 차례가 아닌 Tick에 돌아온다.
    while (rate.Advance(Quarter, Unseen(), 0, {}).evaluatesPose) {
    }

    step = rate.Advance(Quarter, Seen(0.8f), 0, {});
    CHECK(step.mode == PoseUpdateMode::Hold && step.evaluatesPose && step.blend == 1.0f);
    step = rate.Advance(Quarter, Seen(0.8f), 0, {});
    CHECK(step.mode == PoseUpdateMode::Interpolate && rate.Interval() == 2);
}

// 오래 숨었다가 보인 메시는 화면 크기를 듣기 전이라도 그 Tick에 계산한다. 끝내 화면에 없으면
// 1초 뒤에 다시 드물게 계산한다.
TEST(PoseUpdateRate_ShownAgainAfterHiding) {
    constexpr double Quarter = 0.25;
    PoseUpdateRate rate;
    (void)rate.Advance(Quarter, Seen(0.8f), 0, {});
    PoseUpdateRate::View hidden = Unseen();
    hidden.isDrawn = false;
    for (int32 frame = 0; frame < 9; ++frame) {
        (void)rate.Advance(Quarter, hidden, 0, {});
        CHECK(rate.Interval() == 4);
    }

    while (rate.Advance(Quarter, hidden, 0, {}).evaluatesPose) {
    }

    const PoseUpdateStep step = rate.Advance(Quarter, Unseen(), 0, {});
    CHECK(step.evaluatesPose && step.mode == PoseUpdateMode::Hold && rate.Interval() == 2);
    // 꼭 1초까지는 화면에 있는 것으로 본다.
    for (int32 frame = 0; frame < 4; ++frame) {
        (void)rate.Advance(Quarter, Unseen(), 0, {});
        CHECK(rate.Interval() == 2);
    }

    (void)rate.Advance(Quarter, Unseen(), 0, {});
    CHECK(rate.Interval() == 4);
}

TEST(PoseUpdateRate_PlayerMeshesAreAlwaysEvaluated) {
    PoseUpdateRate rate;
    PoseUpdateRate::View view = Seen(0.1f);
    view.isPlayerControlled = true;
    PoseUpdateRate::Overrides overrides;
    overrides.forcedInterval = 9;
    CHECK(IntervalOf(rate, view) == 1 && IntervalOf(rate, view, overrides) == 1);
    // 화면에 없으면 플레이어의 것도 드물게 계산한다.
    view.isDrawn = false;
    CHECK(IntervalOf(rate, view) == 4);
}

// 간격마다 정확히 한 번 계산하고, 그 사이를 보간해 다음 계산 바로 앞 Tick에 닿는다.
TEST(PoseUpdateRate_EvaluatesOncePerInterval) {
    for (int32 interval = 2; interval <= 8; ++interval) {
        for (uint32 offset = 0; offset < 8; ++offset) {
            PoseUpdateRate rate;
            PoseUpdateRate::Overrides overrides;
            overrides.forcedInterval = interval;
            overrides.forcesInterpolation = true;
            // 처음 계산하는 Tick까지 맞춘다.
            for (int32 frame = 0; frame < 2 * interval; ++frame) {
                (void)rate.Advance(Frame, Seen(0.5f), offset, overrides);
            }

            int32 evaluated = 0;
            float shown = 0.0f;
            for (int32 frame = 0; frame < 4 * interval; ++frame) {
                const PoseUpdateStep step = rate.Advance(Frame, Seen(0.5f), offset, overrides);
                CHECK(step.IsValid() && step.mode == PoseUpdateMode::Interpolate);
                if (step.evaluatesPose) {
                    // 앞 계산의 목표에 닿은 뒤다.
                    CHECK(evaluated == 0 || math::Abs(shown - 1.0f) <= Tolerance);
                    shown = 0.0f;
                    ++evaluated;
                }

                shown += (1.0f - shown) * step.blend;
            }

            CHECK(evaluated == 4);
        }
    }
}

// 간격이 어떻게 바뀌어도 지금 간격보다 오래 기다리지 않는다.
TEST(PoseUpdateRate_ChangingIntervalNeverStalls) {
    PoseUpdateRate rate;
    PoseUpdateRate::Overrides overrides;
    uint32 random = 12345;
    int32 waited = 0;
    for (int32 frame = 0; frame < 5000; ++frame) {
        random = random * 1664525u + 1013904223u;
        overrides.forcedInterval = static_cast<int32>((random >> 16) % 12u) + 1;
        const PoseUpdateStep step = rate.Advance(Frame, Seen(0.5f), 3, overrides);
        CHECK(step.IsValid());
        waited = step.evaluatesPose ? 0 : waited + 1;
        CHECK(waited < overrides.forcedInterval);
    }
}

// 어긋남이 다른 메시들은 계산을 Tick마다 고르게 나눈다.
TEST(PoseUpdateRate_SpreadsTheCrowd) {
    constexpr uint32 Count = 30;
    PoseUpdateRate rates[Count];
    for (int32 frame = 0; frame < 60; ++frame) {
        uint32 evaluated = 0;
        for (uint32 index = 0; index < Count; ++index) {
            evaluated += rates[index].Advance(Frame, Seen(0.1f), index, {}).evaluatesPose ? 1u : 0u;
        }

        CHECK(frame < 3 || evaluated == Count / 3);
    }
}

TEST(PoseUpdateRate_InterpolationSettings) {
    PoseUpdateRate rate;
    PoseUpdateRate::Overrides overrides;
    CHECK(IntervalOf(rate, Seen(0.1f)) == 3 && rate.Interpolates());
    overrides.interpolates = false;
    CHECK(IntervalOf(rate, Seen(0.1f), overrides) == 3 && !rate.Interpolates());
    // 끄기가 억지로 보간하기보다 앞선다(UE).
    overrides.forcesInterpolation = true;
    CHECK(IntervalOf(rate, Seen(0.1f), overrides) == 3 && !rate.Interpolates());
    overrides.interpolates = true;
    overrides.forcedInterval = 10;
    CHECK(IntervalOf(rate, Seen(0.1f), overrides) == 10 && rate.Interpolates());
    overrides.forcesInterpolation = false;
    CHECK(IntervalOf(rate, Seen(0.1f), overrides) == 10 && !rate.Interpolates());
    rate.parameters.maxInterpolatedInterval = 10;
    CHECK(IntervalOf(rate, Seen(0.1f), overrides) == 10 && rate.Interpolates());
}

} // namespace pose_update_rate_tests_file
} // namespace rocks::test
