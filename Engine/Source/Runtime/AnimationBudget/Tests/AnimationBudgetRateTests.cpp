// 간격을 정하는 계산의 시험이다(Docs/Design/AnimationBudget 2.2절). UE의 식을 옮긴 함수와 견주고,
// 문서에 적은 성질을 본다.
#include "AnimationBudgetReference.h"
#include "AnimationBudgetTestCrowd.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>

using namespace rocks;
using namespace rocks::animation_budget_test;

namespace animation_budget_rate_tests_file {

float RandomBetween(RandomStream& random, float low, float high) noexcept {
    return low + (high - low) * static_cast<float>(random.NextDouble01());
}

} // namespace animation_budget_rate_tests_file

using namespace animation_budget_rate_tests_file;

TEST(AnimationBudgetRate_MatchesTheUnrealFormula) {
    RandomStream random(20261227);
    SystemAllocator allocator;
    Array<ReferenceComponent> components(allocator);
    Array<ReferenceRate> expected(allocator);
    uint32 differences = 0;
    uint32 fullRates = 0;
    uint32 interpolatedRates = 0;
    uint32 skippingRates = 0;

    for (uint32 trial = 0; trial < 400; ++trial) {
        Crowd crowd;
        AnimationBudgetParameters& parameters = crowd.parameters;
        parameters.budgetMs = RandomBetween(random, 0.1f, 6.0f);
        parameters.minQuality = trial % 4 == 0 ? RandomBetween(random, 0.0f, 1.0f) : 0.0f;
        parameters.maxSkipRate = static_cast<int32>(RandomBetween(random, 2.0f, 30.0f));
        parameters.fullRateFalloff = RandomBetween(random, 0.1f, 0.9f);
        parameters.interpolationFalloff = RandomBetween(random, 0.1f, 0.9f);
        parameters.interpolationMaxRate = static_cast<int32>(RandomBetween(random, 2.0f, 12.0f));
        parameters.maxInterpolatedComponents =
            static_cast<int32>(RandomBetween(random, 0.0f, 40.0f));
        parameters.interpolationCost = RandomBetween(random, 0.1f, 0.9f);
        crowd.externalMs = RandomBetween(random, 0.0f, 0.1f);

        const uint32 count = 1 + static_cast<uint32>(RandomBetween(random, 0.0f, 120.0f));
        const uint32 neverSkip = static_cast<uint32>(RandomBetween(random, 0.0f, 4.0f));
        crowd.AddMany(count);
        for (uint32 index = 0; index < count; ++index) {
            crowd[index].priority.neverSkip = index < neverSkip;
            crowd[index].priority.prefersInterpolation = RandomBetween(random, 0.0f, 1.0f) < 0.7f;
        }

        // 여러 프레임에 걸쳐 비용이 바뀌어도 부드럽게 한 평균까지 같다.
        float averageMs = parameters.initialWorkUnitMs;
        for (uint32 step = 0; step < 5; ++step) {
            components.Clear();
            for (uint32 index = 0; index < count; ++index) {
                crowd[index].costMs = RandomBetween(random, 0.01f, 0.3f);
                CHECK(components
                          .TryPushBack({crowd[index].costMs, crowd[index].priority.neverSkip,
                                        crowd[index].priority.prefersInterpolation})
                          .IsOk());
            }

            crowd.Step();
            ReferenceRates(components.View(), parameters, crowd.deltaSeconds, crowd.externalMs,
                           averageMs, expected);
            REQUIRE(expected.Size() == count);
            for (uint32 index = 0; index < count; ++index) {
                const AnimationBudgetEntry& entry = crowd[index];
                const bool isSame = entry.desiredRate == expected[index].rate &&
                                    entry.desiredInterpolates == expected[index].interpolates;
                differences += isSame ? 0 : 1;
                fullRates += entry.desiredRate == 1 ? 1 : 0;
                interpolatedRates += entry.desiredInterpolates ? 1 : 0;
                skippingRates += entry.desiredRate > 1 && !entry.desiredInterpolates ? 1 : 0;
            }
        }
    }

    CHECK(differences == 0);
    // 세 묶음이 모두 넉넉히 나와야 견준 것이 된다.
    CHECK(fullRates > 5000);
    CHECK(interpolatedRates > 5000);
    CHECK(skippingRates > 5000);
}

TEST(AnimationBudgetRate_EverythingRunsWhenTheBudgetIsEnough) {
    // 재기 전의 어림(0.08ms)으로도 1ms에 들어가는 수다.
    Crowd crowd;
    crowd.AddMany(12, 0.04f);
    for (uint32 frame = 0; frame < 90; ++frame) {
        const AnimationBudgetStats& stats = crowd.Step();
        REQUIRE(stats.planned == 12);
        CHECK(stats.fullRate == 12);
        CHECK(stats.evaluated == 12);
        CHECK(stats.pressure < 1.0f);
        for (const AnimationBudgetEntry& entry : crowd.entries) {
            CHECK(entry.evaluatesPose && entry.rate == 1 && entry.blend == 1.0f);
        }
    }
}

TEST(AnimationBudgetRate_LessImportantComponentsNeverRunMoreOften) {
    Crowd crowd;
    crowd.AddMany(200);
    crowd.Step();
    int32 previous = 0;
    bool seenSkipping = false;
    for (const AnimationBudgetEntry& entry : crowd.entries) {
        // 보간하는 묶음과 건너뛰는 묶음은 저마다 2에서 시작한다. 묶음 안에서만 견준다.
        if (entry.desiredRate > 1 && !entry.desiredInterpolates && !seenSkipping) {
            seenSkipping = true;
            previous = 0;
        }

        CHECK(entry.desiredRate >= previous);
        CHECK(entry.desiredRate <= crowd.parameters.maxSkipRate);
        previous = entry.desiredRate;
    }

    CHECK(seenSkipping);
}

TEST(AnimationBudgetRate_RespectsAVerySmallLimit) {
    Crowd crowd;
    crowd.AddMany(100);
    crowd.parameters.maxSkipRate = 1;
    crowd.Step(40);
    for (const AnimationBudgetEntry& entry : crowd.entries) {
        CHECK(entry.rate == 1 && entry.evaluatesPose && entry.blend == 1.0f);
        CHECK(!entry.interpolates && !entry.desiredInterpolates);
    }

    CHECK(crowd.stats.fullRate == 100 && crowd.stats.interpolated == 0);
}

TEST(AnimationBudgetRate_NeverSkipRunsEveryFrameEvenOverTheBudget) {
    Crowd crowd;
    crowd.AddMany(100);
    // 덜 중요한 뒤쪽을 언제나 계산하게 한다.
    for (uint32 index = 70; index < 100; ++index) {
        crowd[index].priority.neverSkip = true;
    }

    for (uint32 frame = 0; frame < 60; ++frame) {
        crowd.Step();
        for (uint32 index = 70; index < 100; ++index) {
            CHECK(crowd[index].evaluatesPose && crowd[index].rate == 1);
        }
    }

    CHECK(crowd.stats.fullRate == 30);
}

TEST(AnimationBudgetRate_SpentTimeStaysNearTheBudget) {
    Crowd crowd;
    crowd.AddMany(300, 0.05f);
    crowd.Step(120);

    // 간격의 최소공배수보다 긴 동안 평균한다. 전부 계산하면 15ms다.
    float total = 0.0f;
    constexpr uint32 Frames = 600;
    float worst = 0.0f;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        crowd.Step();
        const float spent = static_cast<float>(crowd.stats.evaluated) * 0.05f;
        total += spent;
        worst = math::Max(worst, spent);
    }

    // 가장 드문 간격이 10이라 300개는 1ms에 다 들어가지 못한다. 문서 첫머리의 예(평균 3ms쯤)다.
    CHECK(total / static_cast<float>(Frames) > 2.8f);
    CHECK(total / static_cast<float>(Frames) < 3.4f);
    // 한 프레임에 몰리지 않는다.
    CHECK(worst < 1.6f * total / static_cast<float>(Frames));
}

TEST(AnimationBudgetRate_ExternalTimeIsTakenFromTheBudget) {
    Crowd crowd;
    crowd.AddMany(10, 0.08f);
    crowd.Step(2);
    CHECK(crowd.stats.fullRate == 10);

    crowd.externalMs = 0.9f;
    crowd.Step();
    CHECK(crowd.stats.workUnitBudget < 1.5f);
    CHECK(crowd[9].desiredRate > 1);

    crowd.externalMs = 0.0f;
    crowd.Step();
    CHECK(crowd.stats.fullRate == 10);
}

TEST(AnimationBudgetRate_RecoversAfterTheBudgetWasFullySpentElsewhere) {
    Crowd crowd;
    crowd.AddMany(10, 0.08f);
    crowd.externalMs = 50.0f;
    crowd.Step(240);
    CHECK(math::IsFinite(crowd.stats.pressure));
    CHECK(crowd.stats.isEmergency);

    crowd.externalMs = 0.0f;
    crowd.Step(240);
    CHECK(crowd.stats.pressure < 1.0f);
    CHECK(!crowd.stats.isEmergency);
}

TEST(AnimationBudgetRate_ZeroCostsAreHarmless) {
    Crowd crowd;
    crowd.AddMany(50, 0.0f);
    crowd.Step(600);
    CHECK(crowd.stats.fullRate == 50);
    CHECK(math::IsFinite(crowd.stats.workUnitBudget));
}

TEST(AnimationBudgetRate_UnmeasuredComponentsUseTheInitialEstimate) {
    Crowd crowd;
    crowd.AddMany(10, 100.0f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.isMeasured = false;
    }

    crowd.Step();
    CHECK(math::Abs(crowd.stats.workUnitMs - crowd.parameters.initialWorkUnitMs) < 0.0001f);
    CHECK(crowd.stats.fullRate == 10);
}

TEST(AnimationBudgetRate_PressureFallsWhileNothingIsPlanned) {
    Crowd crowd;
    crowd.AddMany(60, 0.2f);
    crowd.Step(200);
    REQUIRE(crowd.stats.pressure > 5.0f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::Absent;
    }

    crowd.Step(300);
    CHECK(crowd.stats.pressure < 0.1f);
}

TEST(AnimationBudgetRate_EmptyListsDoNothing) {
    Crowd crowd;
    crowd.Step(3);
    CHECK(crowd.stats.planned == 0);
    CHECK(crowd.stats.pressure == 0.0f);
}

TEST(AnimationBudgetRate_ParametersAreClamped) {
    AnimationBudgetParameters parameters;
    CHECK(parameters.Clamped() == parameters);

    parameters.budgetMs = -1.0f;
    parameters.minQuality = 3.0f;
    parameters.maxSkipRate = 0;
    parameters.interpolationMaxRate = 1000;
    parameters.maxInterpolatedComponents = -5;
    parameters.maxOffScreenComponents = 0;
    parameters.stateChangeFrames = 0;
    parameters.reducedWorkMinFrames = 30;
    parameters.reducedWorkMaxFrames = 10;
    parameters.initialWorkUnitMs = 0.0f;
    parameters.pressureSmoothingSpeed = math::Sqrt(-1.0f);
    const AnimationBudgetParameters clamped = parameters.Clamped();
    CHECK(clamped.budgetMs == 0.1f);
    CHECK(clamped.minQuality == 1.0f);
    CHECK(clamped.maxSkipRate == 1);
    CHECK(clamped.interpolationMaxRate == 255);
    CHECK(clamped.maxInterpolatedComponents == 0);
    CHECK(clamped.maxOffScreenComponents == 1);
    CHECK(clamped.stateChangeFrames == 1);
    CHECK(clamped.reducedWorkMinFrames == 30);
    CHECK(clamped.reducedWorkMaxFrames == 30);
    CHECK(clamped.initialWorkUnitMs > 0.0f);
    CHECK(clamped.pressureSmoothingSpeed == AnimationBudgetParameters().pressureSmoothingSpeed);

    AnimationBudgetParameters high;
    high.fullRateFalloff = 5.0f;
    high.interpolationFalloff = 5.0f;
    high.interpolationCost = 5.0f;
    high.reducedWorkMaxPerStep = 1000;
    high.reducedWorkPressure = 1000.0f;
    high.aggressivePressure = 1000.0f;
    high.emergencyPressure = 4.0f;
    high.reducedWorkHysteresis = 50.0f;
    high = high.Clamped();
    CHECK(high.fullRateFalloff == 0.9f && high.interpolationFalloff == 0.9f);
    CHECK(high.interpolationCost == 0.9f && high.reducedWorkMaxPerStep == 255);
    CHECK(high.reducedWorkPressure == 100.0f && high.aggressivePressure == 100.0f);
    CHECK(high.emergencyPressure == 4.0f && high.reducedWorkHysteresis == 2.0f);

    AnimationBudgetParameters low;
    low.fullRateFalloff = 0.0f;
    low.interpolationFalloff = 0.0f;
    low.interpolationCost = 0.0f;
    low.reducedWorkMaxPerStep = 0;
    low.reducedWorkPressure = 0.0f;
    low.aggressivePressure = 0.0f;
    low.emergencyPressure = 0.0f;
    low.reducedWorkHysteresis = -1.0f;
    low = low.Clamped();
    CHECK(low.fullRateFalloff == 0.1f && low.interpolationFalloff == 0.1f);
    CHECK(low.interpolationCost == 0.1f && low.reducedWorkMaxPerStep == 1);
    CHECK(low.reducedWorkPressure == 1.0f && low.aggressivePressure == 1.0f);
    CHECK(low.emergencyPressure == 1.0f && low.reducedWorkHysteresis == 0.0f);
}
