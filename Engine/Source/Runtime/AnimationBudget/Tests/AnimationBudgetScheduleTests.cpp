// 정한 간격으로 프레임마다 무엇을 하는지의 시험이다(Docs/Design/AnimationBudget 2.2–2.4절).
#include "AnimationBudgetTestCrowd.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::animation_budget_test;

TEST(AnimationBudgetSchedule_BlendsReachThePoseBeforeTheNextOne) {
    Crowd crowd;
    crowd.AddMany(40);
    crowd.Step();

    // 보이는 값을 목표 쪽으로 blend만큼 옮긴다. 다음 계산 바로 앞 프레임에 목표와 같아야 한다.
    float shown[40] = {};
    float target[40] = {};
    uint32 checked = 0;
    for (uint32 frame = 0; frame < 600; ++frame) {
        for (uint32 index = 0; index < 40; ++index) {
            crowd[index].costMs = 0.05f + 0.001f * static_cast<float>((frame * 7 + index) % 50);
        }

        crowd.Step();
        for (uint32 index = 0; index < 40; ++index) {
            const AnimationBudgetEntry& entry = crowd[index];
            if (entry.evaluatesPose) {
                if (frame > 0) {
                    CHECK(math::Abs(shown[index] - target[index]) < 0.001f);
                    ++checked;
                }

                target[index] = static_cast<float>(frame);
            }

            CHECK(entry.blend > 0.0f && entry.blend <= 1.0f);
            if (!entry.interpolates) {
                CHECK(entry.blend == 1.0f);
            }

            shown[index] += (target[index] - shown[index]) * entry.blend;
        }
    }

    CHECK(checked > 1000);
}

TEST(AnimationBudgetSchedule_BlendsAreEvenSteps) {
    Crowd crowd;
    crowd.AddMany(40);
    crowd.Step(60);

    // 간격이 바뀌지 않는 컴포넌트 하나를 골라 비율이 1/r로 커지는지 본다.
    uint32 chosen = 0;
    for (uint32 index = 0; index < 40; ++index) {
        if (crowd[index].interpolates && crowd[index].rate >= 4) {
            chosen = index;
            break;
        }
    }

    REQUIRE(chosen != 0);
    const int32 rate = crowd[chosen].rate;
    while (!crowd[chosen].evaluatesPose) {
        crowd.Step();
    }

    for (int32 step = 0; step < rate; ++step) {
        CHECK(crowd[chosen].evaluatesPose == (step == 0));
        CHECK(crowd[chosen].blend == 1.0f / static_cast<float>(rate - step));
        crowd.Step();
    }

    CHECK(crowd[chosen].evaluatesPose);
}

TEST(AnimationBudgetSchedule_RatesDoNotFlicker) {
    Crowd crowd;
    crowd.AddMany(120);
    // 비용이 바뀔 때마다 원하는 간격도 바뀌도록 상한을 멀리 둔다.
    crowd.parameters.maxInterpolatedComponents = 0;
    crowd.parameters.maxSkipRate = 60;
    crowd.Step(300);
    CHECK(crowd.stats.pressure > 4.0f);

    uint64 lastChange[120] = {};
    int32 rates[120] = {};
    for (uint32 index = 0; index < 120; ++index) {
        rates[index] = crowd[index].rate;
    }

    uint32 changes = 0;
    for (uint32 frame = 0; frame < 900; ++frame) {
        // 재는 시간이 크게 흔들린다.
        for (uint32 index = 0; index < 120; ++index) {
            crowd[index].costMs = frame / 25 % 2 == 0 ? 0.06f : 0.14f;
        }

        crowd.Step();
        for (uint32 index = 0; index < 120; ++index) {
            const AnimationBudgetEntry& entry = crowd[index];
            if (entry.rate == rates[index]) {
                continue;
            }

            // 매 프레임 묶음으로 가는 것은 기다리지 않는다.
            if (entry.rate != 1 && rates[index] != 1 && lastChange[index] != 0) {
                CHECK(crowd.frame - lastChange[index] >
                      static_cast<uint64>(crowd.parameters.stateChangeFrames));
                ++changes;
            }

            CHECK(entry.evaluatesPose);
            rates[index] = entry.rate;
            lastChange[index] = crowd.frame;
        }
    }

    CHECK(changes > 20);
}

TEST(AnimationBudgetSchedule_NewComponentsTakeTheirRateAfterTheFirstPose) {
    Crowd crowd;
    crowd.AddMany(200);
    crowd.Step();
    // 아직 pose가 없으므로 모두 계산하되, 간격은 이미 정해졌다.
    CHECK(crowd.stats.evaluated == 200);
    CHECK(crowd.stats.fullRate < 20);
    crowd.Step();
    CHECK(crowd.stats.evaluated < 100);
}

TEST(AnimationBudgetSchedule_EqualSignificanceKeepsTheRegistrationOrder) {
    // 모두 중요도가 같으면 먼저 등록한 것이 앞이다. 프레임마다 순서가 뒤집히지 않는다.
    // 예산(10개 몫)보다 조금 많아 앞의 몇만 매 프레임 계산한다.
    Crowd crowd;
    for (uint32 index = 0; index < 12; ++index) {
        crowd.Add(1.0f);
    }

    crowd.Step(120);
    for (uint32 frame = 0; frame < 60; ++frame) {
        crowd.Step();
        CHECK(crowd[0].desiredRate == 1);
        for (uint32 index = 1; index < 12; ++index) {
            CHECK(crowd[index].desiredInterpolates != crowd[index - 1].desiredInterpolates ||
                  crowd[index].desiredRate >= crowd[index - 1].desiredRate);
        }

        CHECK(crowd[11].desiredRate > 1);
    }
}

TEST(AnimationBudgetSchedule_BecomingImportantTakesEffectAtOnce) {
    // 매 프레임 계산하게 된 것은 지난 간격의 다음 차례를 기다리지 않는다.
    Crowd crowd;
    crowd.AddMany(60);
    crowd.Step(120);

    constexpr uint32 Chosen = 59;
    REQUIRE(crowd[Chosen].rate > 2);
    while (!crowd[Chosen].evaluatesPose) {
        crowd.Step();
    }

    crowd[Chosen].priority.neverSkip = true;
    for (uint32 frame = 0; frame < 5; ++frame) {
        crowd.Step();
        CHECK(crowd[Chosen].evaluatesPose);
        CHECK(crowd[Chosen].rate == 1 && !crowd[Chosen].interpolates);
        CHECK(crowd[Chosen].blend == 1.0f);
    }
}

TEST(AnimationBudgetSchedule_ReturningComponentsTakeTheirRateAtOnce) {
    // 간격을 막 바꾼 뒤 사라졌다 돌아온 것은 남은 기다림을 이어 가지 않는다.
    Crowd crowd;
    crowd.AddMany(60);
    crowd.Step(120);

    constexpr uint32 Chosen = 59;
    while (!crowd[Chosen].evaluatesPose || crowd[Chosen].stateChangeWait <= 2) {
        crowd.Step();
    }

    const int32 oldRate = crowd[Chosen].rate;
    REQUIRE(oldRate > 2);
    crowd[Chosen].presence = AnimationBudgetPresence::Absent;
    crowd.Step();
    CHECK(!crowd[Chosen].evaluatesPose);

    // 돌아올 때는 예산이 넉넉해져 원하는 간격이 달라져 있다.
    crowd.parameters.interpolationMaxRate = 2;
    crowd.parameters.maxSkipRate = 2;
    crowd[Chosen].presence = AnimationBudgetPresence::OnScreen;
    crowd.Step();
    CHECK(crowd[Chosen].evaluatesPose);
    CHECK(crowd[Chosen].desiredRate == 2);
    CHECK(crowd[Chosen].rate == 2);
}

TEST(AnimationBudgetSchedule_EvaluationsStaySpreadAfterACameraCut) {
    Crowd crowd;
    crowd.AddMany(300);
    crowd.Step(60);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::Absent;
    }

    crowd.Step(10);
    CHECK(crowd.stats.planned == 0 && crowd.stats.evaluated == 0);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OnScreen;
    }

    // 돌아온 프레임에는 모두 새 pose를 바로 보인다.
    crowd.Step();
    CHECK(crowd.stats.evaluated == 300);
    for (const AnimationBudgetEntry& entry : crowd.entries) {
        CHECK(entry.blend == 1.0f);
    }

    crowd.Step(60);
    uint32 most = 0;
    uint32 total = 0;
    for (uint32 frame = 0; frame < 120; ++frame) {
        crowd.Step();
        most = math::Max(most, crowd.stats.evaluated);
        total += crowd.stats.evaluated;
    }

    CHECK(most * 120 < 2 * total);
}

TEST(AnimationBudgetSchedule_RequestedPosesRunAtOnce) {
    Crowd crowd;
    crowd.AddMany(200);
    crowd.Step(60);
    uint32 waiting = 0;
    for (uint32 index = 0; index < 200; ++index) {
        const uint64 phase =
            (crowd.frame + crowd[index].frameOffset) % static_cast<uint64>(crowd[index].rate);
        if (crowd[index].rate >= 6 && phase == 2) {
            waiting = index;
        }
    }

    REQUIRE(waiting != 0);
    crowd[waiting].poseRequested = true;
    crowd.Step();
    CHECK(crowd[waiting].evaluatesPose && crowd[waiting].blend == 1.0f);
    CHECK(!crowd[waiting].poseRequested);
    crowd.Step();
    CHECK(!crowd[waiting].evaluatesPose);

    // 화면 밖에서 한 요청은 돌아올 때까지 남는다.
    crowd[waiting].presence = AnimationBudgetPresence::Absent;
    crowd[waiting].poseRequested = true;
    crowd.Step();
    CHECK(!crowd[waiting].evaluatesPose && crowd[waiting].poseRequested);
}

TEST(AnimationBudgetSchedule_OnlyTheMostImportantRunOffScreen) {
    Crowd crowd;
    crowd.AddMany(20, 0.01f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OffScreen;
        entry.poseRequested = false;
    }

    // 앞쪽이 중요한데, 하나는 뒤에서 앞으로 올린다.
    crowd[19].priority.significance = 100.0f;
    crowd.Step();
    CHECK(crowd.stats.planned == 4);
    CHECK(crowd[19].isPlanned && crowd[0].isPlanned && crowd[1].isPlanned && crowd[2].isPlanned);
    CHECK(!crowd[3].isPlanned && !crowd[3].evaluatesPose);

    // 화면에 있는 것은 이 수에 들지 않는다.
    crowd[10].presence = AnimationBudgetPresence::OnScreen;
    crowd.Step();
    CHECK(crowd.stats.planned == 5);
}

TEST(AnimationBudgetSchedule_OffScreenPosesAreNotBlended) {
    Crowd crowd;
    crowd.AddMany(4, 2.0f);
    crowd.Step(30);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OffScreen;
    }

    for (uint32 frame = 0; frame < 60; ++frame) {
        crowd.Step();
        for (const AnimationBudgetEntry& entry : crowd.entries) {
            CHECK(entry.blend == 1.0f);
        }
    }
}

TEST(AnimationBudgetSchedule_GroupsShareTheShortestInterval) {
    Crowd crowd;
    crowd.AddMany(200);
    // 가장 중요한 0번이 뒤쪽 150번을 따르고, 198번도 150번을 따른다.
    crowd[0].leader = 150;
    crowd[198].leader = 150;
    crowd[0].priority.neverSkip = true;
    for (uint32 frame = 0; frame < 60; ++frame) {
        crowd.Step();
        CHECK(crowd[150].rate == 1 && crowd[150].evaluatesPose);
        CHECK(crowd[0].evaluatesPose && crowd[198].evaluatesPose && crowd[198].rate == 1);
    }

    // 묶음이 모두 드물어도 같은 프레임에 같은 비율로 움직인다.
    crowd[0].priority.neverSkip = false;
    crowd[0].priority.significance = 0.5f;
    bool skipped = false;
    for (uint32 frame = 0; frame < 120; ++frame) {
        crowd.Step();
        CHECK(crowd[150].evaluatesPose == crowd[198].evaluatesPose);
        CHECK(crowd[150].evaluatesPose == crowd[0].evaluatesPose);
        CHECK(crowd[150].blend == crowd[198].blend && crowd[150].rate == crowd[198].rate);
        skipped |= !crowd[150].evaluatesPose;
    }

    CHECK(skipped);

    // follower가 청한 pose도 leader가 바로 계산한다.
    while (crowd[150].evaluatesPose) {
        crowd.Step();
    }

    crowd[198].poseRequested = true;
    crowd.Step();
    CHECK(crowd[150].evaluatesPose && !crowd[198].poseRequested && !crowd[150].poseRequested);
}

TEST(AnimationBudgetSchedule_OffScreenGroupsUseOneSlot) {
    Crowd crowd;
    crowd.AddMany(12, 0.01f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.presence = AnimationBudgetPresence::OffScreen;
    }

    // 0–2번이 11번을 따른다. 11번이 뽑히지 않으면 함께 빠진다.
    crowd[0].leader = 11;
    crowd[1].leader = 11;
    crowd[2].leader = 11;
    crowd.Step();
    CHECK(crowd.stats.planned == 4);
    CHECK(!crowd[0].isPlanned && !crowd[11].isPlanned);
    CHECK(crowd[3].isPlanned && crowd[6].isPlanned && !crowd[7].isPlanned);

    crowd[11].priority.significance = 50.0f;
    crowd.Step();
    CHECK(crowd.stats.planned == 7);
    CHECK(crowd[11].isPlanned && crowd[0].isPlanned && crowd[2].isPlanned);
    CHECK(crowd[5].isPlanned && !crowd[6].isPlanned);
}

TEST(AnimationBudgetSchedule_SameInputGivesTheSameResult) {
    Crowd first;
    Crowd second;
    first.AddMany(150);
    second.AddMany(150);
    for (uint32 frame = 0; frame < 200; ++frame) {
        for (uint32 index = 0; index < 150; ++index) {
            const float cost = 0.02f + 0.003f * static_cast<float>((frame + index * 13) % 40);
            first[index].costMs = cost;
            second[index].costMs = cost;
        }

        first.Step();
        second.Step();
        for (uint32 index = 0; index < 150; ++index) {
            CHECK(first[index].evaluatesPose == second[index].evaluatesPose);
            CHECK(first[index].blend == second[index].blend);
        }
    }

    // 되돌린 배분기는 새 배분기와 같다.
    first.planner.Reset();
    AnimationBudgetPlanner fresh(second.allocator);
    CHECK(fresh.Reserve(second.entries.Size()).IsOk());
    const AnimationBudgetStats a =
        first.planner.Plan(first.entries.View(), {first.parameters, 0.016f, 0.0f, first.frame});
    const AnimationBudgetStats b =
        fresh.Plan(second.entries.View(), {second.parameters, 0.016f, 0.0f, second.frame});
    CHECK(a.workUnitMs == b.workUnitMs && a.pressure == b.pressure && a.evaluated == b.evaluated);
}

TEST(AnimationBudgetSchedule_ReserveFailuresKeepTheOldCapacity) {
    Crowd crowd;
    crowd.AddMany(8);
    test::NFailAllocator failing(crowd.allocator);
    AnimationBudgetPlanner planner(failing);
    REQUIRE(planner.Reserve(8).IsOk());
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        failing.FailOnAttempt(attempt);
        const Result<void> reserved = planner.Reserve(1000);
        REQUIRE(!reserved);
        CHECK(reserved.Error() == ErrorCode::OutOfMemory);
        // 있던 자리로는 그대로 배분한다.
        const AnimationBudgetStats stats =
            planner.Plan(crowd.entries.View(), {crowd.parameters, 0.016f, 0.0f, attempt});
        CHECK(stats.planned == 8);
    }

    failing.DisableFailure();
    CHECK(planner.Reserve(1000).IsOk());
}
