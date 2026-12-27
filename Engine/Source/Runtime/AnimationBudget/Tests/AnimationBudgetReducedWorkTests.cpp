// 예산을 크게 넘을 때 일을 줄이고 되돌리는 차례의 시험이다(Docs/Design/AnimationBudget 2.2–2.3절).
#include "AnimationBudgetTestCrowd.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

using namespace rocks;
using namespace rocks::animation_budget_test;

namespace animation_budget_reduced_work_tests_file {

// 듣는 곳이 있는 무리다. cost로 압박을 정한다.
void Fill(Crowd& crowd, uint32 count, float costMs) noexcept {
    crowd.AddMany(count, costMs);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.canReduceWork = true;
    }
}

void SetCosts(Crowd& crowd, float costMs) noexcept {
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.costMs = costMs;
    }
}

} // namespace animation_budget_reduced_work_tests_file

using namespace animation_budget_reduced_work_tests_file;

TEST(AnimationBudgetReducedWork_StartsWithTheLeastImportant) {
    // 20개 × 0.09ms = 1.8 (1.5보다 크고 2보다 작다)
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    while (crowd.Step().reducedWork == 0) {
        REQUIRE(crowd.frame < 2000);
    }

    CHECK(crowd.stats.reducedWork == 1);
    CHECK(crowd[19].reducedWork);
    // 압박이 낮으면 20프레임에 하나씩이다.
    crowd.Step(19);
    CHECK(crowd.stats.reducedWork == 1);
    crowd.Step();
    CHECK(crowd.stats.reducedWork == 2 && crowd[18].reducedWork);

    // 매 프레임 계산하는 것까지는 줄이지 않는다.
    crowd.Step(2000);
    CHECK(crowd.stats.reducedWork > 10);
    CHECK(!crowd[0].reducedWork);
}

TEST(AnimationBudgetReducedWork_RestoresTheMostImportantFirst) {
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    crowd.Step(2000);
    // 1.25와 1.5 사이에서는 줄이지도 되돌리지도 않는다. 매 프레임 묶음의 앞 절반에 든 것만
    // 예외다.
    SetCosts(crowd, 0.07f);
    crowd.Step(400);
    const uint32 before = crowd.stats.reducedWork;
    uint32 first = 0;
    while (!crowd[first].reducedWork) {
        ++first;
    }

    CHECK(before == 20 - first && first <= crowd.stats.fullRate / 2);
    crowd.Step(400);
    CHECK(crowd.stats.reducedWork == before);

    SetCosts(crowd, 0.03f);
    while (crowd.Step().reducedWork == before) {
        REQUIRE(crowd.frame < 6000);
    }

    CHECK(crowd.stats.reducedWork == before - 1);
    CHECK(!crowd[first].reducedWork && crowd[19].reducedWork);
    crowd.Step(1000);
    CHECK(crowd.stats.reducedWork == 0);
}

TEST(AnimationBudgetReducedWork_HighPressureReducesMoreAndFaster) {
    Crowd crowd;
    Fill(crowd, 100, 0.2f);
    crowd.Step(300);
    // 압박이 4를 넘으면 2프레임에 4개씩이다.
    CHECK(crowd.stats.isEmergency);
    CHECK(crowd.stats.reducedWork == 100 - crowd.stats.fullRate);

    // 한 번에 하나씩이면 몇 배 오래 걸린다.
    const auto framesToReduceHalf = [](int32 perStep) noexcept {
        Crowd counted;
        Fill(counted, 100, 0.2f);
        counted.parameters.reducedWorkMaxPerStep = perStep;
        uint32 frames = 0;
        while (counted.Step().reducedWork < 50 && frames < 1000) {
            ++frames;
        }

        return frames;
    };

    const uint32 four = framesToReduceHalf(4);
    const uint32 one = framesToReduceHalf(1);
    CHECK(four < 120);
    CHECK(one > four + 50 && one < 1000);
}

TEST(AnimationBudgetReducedWork_ForbiddenComponentsAreReducedOnlyInAnEmergency) {
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.priority.allowReducedWork = false;
    }

    crowd[5].priority.neverSkip = true;
    crowd.Step(1000);
    CHECK(crowd.stats.reducedWork == 0);

    SetCosts(crowd, 0.2f);
    crowd.Step(600);
    CHECK(crowd.stats.isEmergency);
    CHECK(crowd.stats.reducedWork > 10);
    CHECK(!crowd[5].reducedWork);

    // 급한 동안에는 줄였다 되돌리기를 되풀이하지 않는다.
    for (uint32 frame = 0; frame < 120; ++frame) {
        const uint32 before = crowd.stats.reducedWork;
        crowd.Step();
        CHECK(crowd.stats.reducedWork >= before);
    }

    // 압박이 낮아지면 되돌린다. 한꺼번에 하지 않는다. 압박이 1.5보다 커도 되돌린다.
    SetCosts(crowd, 0.1f);
    const uint32 reduced = crowd.stats.reducedWork;
    while (crowd.Step().isEmergency) {
        REQUIRE(crowd.frame < 6000);
    }

    CHECK(crowd.stats.pressure < 2.25f);
    CHECK(crowd.stats.reducedWork + 4 >= reduced);
    crowd.Step(1000);
    CHECK(crowd.stats.pressure > 1.5f);
    CHECK(crowd.stats.reducedWork == 0);
}

TEST(AnimationBudgetReducedWork_EmergencyHasAMargin) {
    Crowd crowd;
    Fill(crowd, 20, 0.2f);
    crowd.Step(300);
    REQUIRE(crowd.stats.isEmergency);

    // 압박 2.4: 시작하는 값(2.5)보다 작지만 끝나는 값(2.25)보다 크다.
    SetCosts(crowd, 0.12f);
    crowd.Step(600);
    CHECK(crowd.stats.pressure < 2.45f);
    CHECK(crowd.stats.isEmergency);

    SetCosts(crowd, 0.11f);
    crowd.Step(600);
    CHECK(!crowd.stats.isEmergency);

    SetCosts(crowd, 0.12f);
    crowd.Step(600);
    CHECK(!crowd.stats.isEmergency);
}

TEST(AnimationBudgetReducedWork_ChangedPrioritiesRestoreAtOnce) {
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    crowd.Step(2000);
    REQUIRE(crowd[19].reducedWork && crowd[18].reducedWork && crowd[17].reducedWork);
    crowd[19].priority.allowReducedWork = false;
    crowd[18].priority.neverSkip = true;
    crowd.Step();
    CHECK(!crowd[19].reducedWork && !crowd[18].reducedWork && crowd[17].reducedWork);
}

TEST(AnimationBudgetReducedWork_OffScreenCandidatesAreReducedAtOnce) {
    Crowd crowd;
    Fill(crowd, 8, 0.01f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OffScreen;
    }

    crowd[1].priority.allowReducedWork = false;
    crowd[2].priority.neverSkip = true;
    crowd[3].canReduceWork = false;
    crowd.Step();
    // 계산할 자리를 얻지 못한 것도 줄인다.
    CHECK(crowd[0].reducedWork && crowd[7].reducedWork && !crowd[7].isPlanned);
    CHECK(!crowd[1].reducedWork && !crowd[2].reducedWork && !crowd[3].reducedWork);

    // 압박이 낮아도 화면 밖에서는 되돌리지 않는다.
    crowd.Step(100);
    CHECK(crowd[0].reducedWork && crowd[7].reducedWork);

    // 돌아온 것은 그 프레임에 되돌린다.
    crowd[0].presence = AnimationBudgetPresence::OnScreen;
    crowd.Step();
    CHECK(!crowd[0].reducedWork && crowd[7].reducedWork);
}

TEST(AnimationBudgetReducedWork_ReturningUnderPressureStaysReduced) {
    Crowd crowd;
    Fill(crowd, 40, 0.09f);
    crowd[39].presence = AnimationBudgetPresence::OffScreen;
    crowd.Step(400);
    REQUIRE(crowd[39].reducedWork && crowd.stats.pressure > 1.5f);
    crowd[39].presence = AnimationBudgetPresence::OnScreen;
    crowd.Step();
    CHECK(crowd[39].reducedWork);

    // 이번 프레임만 여유로워 보여도, 부드럽게 한 압박이 높으면 줄인 채로 둔다.
    crowd[39].presence = AnimationBudgetPresence::OffScreen;
    crowd.Step();
    crowd[39].presence = AnimationBudgetPresence::OnScreen;
    crowd.parameters.budgetMs = 100.0f;
    crowd.Step();
    CHECK(crowd.stats.pressure > 1.5f && crowd[39].reducedWork);
}

TEST(AnimationBudgetReducedWork_ACrowdReturningTogetherIsNotToggled) {
    // 모두 돌아온 프레임에는 부드럽게 한 압박이 아직 낮다. 200개를 켰다가 다시 끄면 안 된다.
    Crowd crowd;
    Fill(crowd, 200, 0.05f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OffScreen;
    }

    crowd.Step(200);
    REQUIRE(crowd.stats.reducedWork == 200 && crowd.stats.pressure < 1.0f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OnScreen;
    }

    for (uint32 frame = 0; frame < 300; ++frame) {
        CHECK(crowd.Step().reducedWork == 200);
    }
}

TEST(AnimationBudgetReducedWork_ReturningInACalmFrameRestoresWhateverTheReason) {
    for (const bool isCandidate : {false, true}) {
        Crowd crowd;
        Fill(crowd, 60, 0.1f);
        crowd.Step(600);
        const uint32 reduced = crowd.stats.reducedWork;
        REQUIRE(reduced > 40);
        for (AnimationBudgetEntry& entry : crowd.entries) {
            entry.presence =
                isCandidate ? AnimationBudgetPresence::OffScreen : AnimationBudgetPresence::Absent;
        }

        // 나가 있는 동안 부하가 사라졌다. 많이 되돌리기 전에 돌아온다.
        SetCosts(crowd, 0.01f);
        crowd.Step(120);
        REQUIRE(crowd.stats.reducedWork > 30);
        for (AnimationBudgetEntry& entry : crowd.entries) {
            entry.presence = AnimationBudgetPresence::OnScreen;
        }

        // 평균 비용이 새 값으로 내려온 뒤에 돌아와야 압박이 낮다.
        crowd.Step();
        if (crowd.stats.reducedWork != 0) {
            crowd.Step(120);
        }

        for (AnimationBudgetEntry& entry : crowd.entries) {
            entry.presence =
                isCandidate ? AnimationBudgetPresence::OffScreen : AnimationBudgetPresence::Absent;
            entry.reducedWork = true;
        }

        crowd.Step();
        for (AnimationBudgetEntry& entry : crowd.entries) {
            entry.presence = AnimationBudgetPresence::OnScreen;
        }

        CHECK(crowd.Step().reducedWork == 0);
    }
}

TEST(AnimationBudgetReducedWork_ComponentsThatBecomeImportantAreRestored) {
    // 압박이 줄이지도 되돌리지도 않는 자리에 있어도, 가장 중요해진 것은 되돌린다.
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    crowd.Step(2000);
    REQUIRE(crowd[19].reducedWork && crowd.stats.pressure > 1.5f && crowd.stats.fullRate >= 2);
    crowd[19].priority.significance = 1000.0f;
    crowd.Step(60);
    CHECK(crowd[19].desiredRate == 1 && !crowd[19].reducedWork);

    // 경계에 있는 것이 켜졌다 꺼지기를 되풀이하지 않는다.
    crowd.Step(600);
    const uint32 before = crowd.stats.reducedWork;
    for (uint32 frame = 0; frame < 600; ++frame) {
        CHECK(crowd.Step().reducedWork == before);
    }
}

TEST(AnimationBudgetReducedWork_RestoresWhatIsSeenFirst) {
    Crowd crowd;
    Fill(crowd, 30, 0.01f);
    crowd.Step();
    for (uint32 index = 0; index < 30; ++index) {
        crowd[index].reducedWork = true;
    }

    // 더 중요한 앞의 스물이 보이지 않는다.
    for (uint32 index = 0; index < 20; ++index) {
        crowd[index].presence = AnimationBudgetPresence::Absent;
    }

    while (crowd.Step().reducedWork > 20) {
        REQUIRE(crowd.frame < 2000);
    }

    for (uint32 index = 0; index < 30; ++index) {
        CHECK(crowd[index].reducedWork == (index < 20));
    }

    crowd.Step(600);
    CHECK(crowd.stats.reducedWork == 0);
}

TEST(AnimationBudgetReducedWork_EmergenciesCanBeTurnedOff) {
    Crowd crowd;
    Fill(crowd, 40, 0.3f);
    crowd.parameters.allowEmergencyReduction = false;
    for (uint32 index = 0; index < 20; ++index) {
        crowd[index].priority.allowReducedWork = false;
    }

    crowd.Step(600);
    CHECK(crowd.stats.pressure > crowd.parameters.emergencyPressure);
    CHECK(!crowd.stats.isEmergency);
    CHECK(crowd.stats.reducedWork == 20);
    for (uint32 index = 0; index < 20; ++index) {
        CHECK(!crowd[index].reducedWork);
    }
}

TEST(AnimationBudgetReducedWork_VeryLargeSettingsStillRecover) {
    Crowd crowd;
    Fill(crowd, 20, 0.05f);
    crowd.parameters.emergencyPressure = 3.0e38f;
    crowd.parameters.aggressivePressure = 3.0e38f;
    crowd.parameters.reducedWorkHysteresis = 1000.0f;
    crowd.parameters = crowd.parameters.Clamped();
    crowd.externalMs = 50.0f;
    crowd.Step(600);
    CHECK(math::IsFinite(crowd.stats.pressure));
    CHECK(crowd.stats.reducedWork > 0);

    crowd.externalMs = 0.0f;
    SetCosts(crowd, 0.02f);
    crowd.Step(1200);
    CHECK(crowd.stats.pressure < 0.5f);
    CHECK(!crowd.stats.isEmergency && crowd.stats.reducedWork == 0);
}

TEST(AnimationBudgetReducedWork_AllowingLaterForgetsTheEmergency) {
    Crowd crowd;
    Fill(crowd, 20, 0.2f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.priority.allowReducedWork = false;
    }

    crowd.Step(600);
    REQUIRE(crowd[19].reducedWork && crowd[19].reducedInEmergency);

    // 줄여도 되게 바꾸면 급해서 줄인 것이 아니다. 급한 때가 끝나도 줄인 채로 있는다.
    crowd[19].priority.allowReducedWork = true;
    SetCosts(crowd, 0.1f);
    for (uint32 frame = 0; frame < 1000; ++frame) {
        crowd.Step();
        CHECK(crowd[19].reducedWork);
    }

    CHECK(!crowd.stats.isEmergency && crowd.stats.pressure > 1.5f);
    CHECK(crowd.stats.reducedWork == 1 && crowd[19].reducedWork);

    // 다시 막으면 바로 되돌린다.
    crowd[19].priority.allowReducedWork = false;
    crowd.Step();
    CHECK(!crowd[19].reducedWork);
}

TEST(AnimationBudgetReducedWork_LosingTheListenerForgetsTheState) {
    Crowd crowd;
    Fill(crowd, 20, 0.09f);
    crowd.Step(2000);
    REQUIRE(crowd[19].reducedWork);
    crowd[19].canReduceWork = false;
    crowd.Step();
    CHECK(!crowd[19].reducedWork);

    // 다시 듣기 시작하면 새로 정해 알린다.
    crowd[19].canReduceWork = true;
    crowd.Step(60);
    CHECK(crowd[19].reducedWork);
}

TEST(AnimationBudgetReducedWork_SilentComponentsAreNotCounted) {
    Crowd crowd;
    crowd.AddMany(40, 0.2f);
    crowd[10].canReduceWork = true;
    crowd.Step(300);
    // 듣는 곳이 하나뿐이면 그것이 가장 덜 중요하지 않아도 줄인다.
    CHECK(crowd.stats.reducedWork == 1 && crowd[10].reducedWork);
}
