// 디버그 표시와 억지로 정한 간격의 시험이다(Docs/Design/AnimationBudget 4장).
#include "../Private/AnimationBudgetDebugText.h"
#include "../Private/AnimationBudgetTrace.h"
#include "AnimationBudgetScene.h"
#include "AnimationBudgetTestCrowd.h"

#include <Core/Math/Color.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>

namespace rocks::test {
namespace animation_budget_debug_tests_file {

using namespace animation_budget_fixture;
using animation_budget_test::Crowd;

constexpr usize TextBytes = 256;

bool IsEntryText(const AnimationBudgetEntry& entry, StringView expected) noexcept {
    char buffer[TextBytes];
    FixedStringBuilder text(buffer);
    AppendBudgetEntryText(entry, text);
    return text.View() == expected;
}

// 줄의 첫 조각이다.
StringView LineText(const DebugTextBatch& batch, usize line) noexcept {
    return line < batch.Lines().Size() && !batch.RunsOf(batch.Lines()[line]).IsEmpty()
               ? batch.TextOf(batch.RunsOf(batch.Lines()[line])[0])
               : StringView();
}

// 정한 간격을 바로 쓰고, 끄면 바로 원래 간격으로 돌아간다. neverSkip은 그대로 둔다.
TEST(AnimationBudgetDebug_ForcedRateReplacesThePlan) {
    Crowd crowd;
    crowd.AddMany(20, 0.01f);
    crowd[4].priority.neverSkip = true;
    crowd[6].canReduceWork = true;
    crowd[4].canReduceWork = true;
    crowd.Step(30);
    CHECK(crowd.stats.fullRate == 20);

    crowd.force.rate = 4;
    crowd.force.interpolates = true;
    crowd.force.reducesWork = true;
    crowd.Step();
    CHECK(crowd.stats.fullRate == 1 && crowd.stats.interpolated == 19);
    CHECK(crowd.stats.reducedWork == 1 && crowd[6].reducedWork && !crowd[4].reducedWork);
    uint32 evaluated = 0;
    for (int frame = 0; frame < 4; ++frame) {
        crowd.Step();
        evaluated += crowd.stats.evaluated;
        CHECK(crowd[4].evaluatesPose && crowd[4].rate == 1);
    }

    CHECK(evaluated == 19 + 4);

    crowd.force.interpolates = false;
    crowd.force.reducesWork = false;
    crowd.Step();
    CHECK(crowd.stats.skipping == 19 && crowd.stats.reducedWork == 0);

    crowd.force = {};
    crowd.Step();
    CHECK(crowd.stats.fullRate == 20 && crowd.stats.evaluated == 20);
}

// 예산이 모자라 드물게 계산하던 무리도, 긴 간격을 끄면 그 간격을 기다리지 않는다. 억지로 줄인
// 일도 바로 되돌린다.
TEST(AnimationBudgetDebug_ForcingLeavesNothingBehind) {
    Crowd crowd;
    crowd.parameters.budgetMs = 1.0f;
    crowd.parameters.maxSkipRate = 4;
    crowd.parameters.reducedWorkPressure = 100.0f;
    crowd.parameters.allowEmergencyReduction = false;
    crowd.AddMany(30, 0.1f);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        entry.canReduceWork = true;
    }

    crowd.Step(60);
    REQUIRE(crowd.stats.skipping > 0 && crowd.stats.reducedWork == 0);
    crowd.force.rate = 255;
    crowd.force.reducesWork = true;
    crowd.Step(20);
    CHECK(crowd.stats.skipping == 30 && crowd.stats.reducedWork == 30);

    crowd.force = {};
    crowd.Step();
    CHECK(crowd.stats.reducedWork == 0);
    bool wasEvaluated[30] = {};
    for (int frame = 0; frame < 4; ++frame) {
        for (uint32 index = 0; index < 30; ++index) {
            CHECK(crowd[index].rate <= 4);
            wasEvaluated[index] |= crowd[index].evaluatesPose;
        }

        crowd.Step();
    }

    for (const bool evaluated : wasEvaluated) {
        CHECK(evaluated);
    }
}

// 급한 상태라도 억지로 정한 동안에는 줄이지 않으므로 알리지 않는다.
TEST(AnimationBudgetDebug_ForcingHidesTheEmergency) {
    Crowd crowd;
    crowd.parameters.budgetMs = 0.1f;
    crowd.AddMany(100, 0.1f);
    crowd.Step(200);
    REQUIRE(crowd.stats.isEmergency);
    crowd.force.rate = 2;
    crowd.Step();
    CHECK(!crowd.stats.isEmergency);
    crowd.force = {};
    crowd.Step();
    CHECK(crowd.stats.isEmergency);
}

// 카운터는 프로세스에 하나라서, 예산을 끄거나 World가 내려가면 0으로 돌려놓는다.
TEST(AnimationBudgetDebug_CountersEndWithTheBudget) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(!scene.Add().IsNull() && !scene.Add().IsNull());
    scene.Enable();
    scene.Run();
    CHECK(TracedPlannedCount() == 2);
    scene.Budget().SetEnabled(false);
    scene.Run();
    CHECK(TracedPlannedCount() == 0);
    scene.Enable();
    scene.Run();
    CHECK(TracedPlannedCount() == 2);
    REQUIRE(scene.StartWorld([](WorldDesc&) noexcept {}));
    scene.Run();
    CHECK(TracedPlannedCount() == 0);
}

TEST(AnimationBudgetDebug_EntryTextShowsWhatTheMeshGets) {
    AnimationBudgetEntry entry;
    entry.priority.significance = 0.85f;
    CHECK(IsEntryText(entry, "0.85 paused"));
    entry.isPlanned = true;
    CHECK(IsEntryText(entry, "0.85 1/1"));
    entry.rate = 4;
    entry.interpolates = true;
    entry.reducedWork = true;
    entry.costMs = 0.05f;
    entry.isMeasured = true;
    CHECK(IsEntryText(entry, "0.85 1/4 I Lo 0.050ms"));
}

TEST(AnimationBudgetDebug_SummaryWarnsOverTheBudget) {
    BudgetScene scene;
    DebugTextBatch batch(scene.fixture.allocator);
    AnimationBudgetStats stats;
    stats.planned = 12;
    stats.fullRate = 3;
    stats.interpolated = 4;
    stats.skipping = 5;
    stats.evaluated = 6;
    stats.reducedWork = 2;
    stats.spentMs = 0.5f;
    stats.pressure = 1.25f;
    AddBudgetSummary(stats, 1.0f, batch);
    REQUIRE(batch.Lines().Size() == 2);
    CHECK(LineText(batch, 0) == "Animation budget: 0.500 / 1.000 ms, pressure 1.25");
    CHECK(LineText(batch, 1) == "12 planned: 3 every frame, 4 interpolated, 5 skipping; 6 "
                                "evaluated, 2 with reduced work");
    CHECK(batch.RunsOf(batch.Lines()[0])[0].color == Color::White());

    batch.Clear();
    stats.spentMs = 1.5f;
    stats.isEmergency = true;
    AddBudgetSummary(stats, 1.0f, batch);
    REQUIRE(batch.Lines().Size() == 3);
    CHECK(batch.RunsOf(batch.Lines()[0])[0].color == Color::Red());
}

#if ROCKS_DEBUG_DRAWING
// CVar로 켜면 묶음마다 한 번 적는다. 멈춘 World에서도 보인다.
TEST(AnimationBudgetDebug_DrawsOneLabelForEveryGroup) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    auto* const texts = scene.Current().GetSubsystem<DebugTextSubsystem>();
    REQUIRE(texts != nullptr);
    const ObjectHandle leader = scene.Add();
    const ObjectHandle follower = scene.Add();
    REQUIRE(!scene.Add().IsNull());
    REQUIRE(scene.Mesh(follower, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetLeaderPoseComponent(leader));
    }));
    const DebugDrawView view;
    scene.Run();
    texts->DrawSources(&view);
    CHECK(texts->SourceBatch().IsEmpty());

    REQUIRE(scene.settings.Assign("animation_budget.debug_draw", "true"));
    texts->DrawSources(&view);
    CHECK(LineText(texts->SourceBatch(), 0) == "Animation budget: off" &&
          texts->SourceBatch().Labels().IsEmpty());

    scene.Enable();
    scene.Run(30);
    texts->DrawSources(&view);
    CHECK(texts->SourceBatch().Lines().Size() >= 2 && texts->SourceBatch().Labels().Size() == 2);
    scene.Current().SetPaused(true);
    scene.Run(2);
    texts->DrawSources(&view);
    CHECK(texts->SourceBatch().Labels().Size() == 2);
}

#endif // ROCKS_DEBUG_DRAWING

#if !ROCKS_BUILD_RELEASE
// CVar의 간격이 World의 메시에 닿는다.
TEST(AnimationBudgetDebug_ForcedRateComesFromTheConsole) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Add();
    AnimationBudgetParameters plenty;
    plenty.budgetMs = 1000.0f;
    scene.Enable(plenty);
    scene.Run(5);
    CHECK(scene.CountFresh(mesh, 10) == 10);
    REQUIRE(scene.settings.Assign("animation_budget.debug_force_rate", "5"));
    scene.Run();
    CHECK(scene.CountFresh(mesh, 10) == 2);
    REQUIRE(scene.settings.Assign("animation_budget.debug_force_rate", "0"));
    scene.Run();
    CHECK(scene.CountFresh(mesh, 10) == 10);
}

// 세 변수가 저마다 자기 값을 정하고, 간격은 0부터 255까지다.
TEST(AnimationBudgetDebug_ForceVariables) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    AnimationBudgetForce force = ReadAnimationBudgetForce();
    CHECK(!force.IsActive() && !force.interpolates && !force.reducesWork);
    REQUIRE(scene.settings.Assign("animation_budget.debug_force_rate", "255"));
    CHECK(ReadAnimationBudgetForce().rate == 255);
    (void)scene.settings.Assign("animation_budget.debug_force_rate", "256");
    CHECK(ReadAnimationBudgetForce().rate == 255);
    (void)scene.settings.Assign("animation_budget.debug_force_rate", "-1");
    CHECK(ReadAnimationBudgetForce().rate >= 0);
    REQUIRE(scene.settings.Assign("animation_budget.debug_force_interpolation", "true"));
    force = ReadAnimationBudgetForce();
    CHECK(force.interpolates && !force.reducesWork);
    REQUIRE(scene.settings.Assign("animation_budget.debug_force_interpolation", "false") &&
            scene.settings.Assign("animation_budget.debug_force_reduced_work", "true"));
    force = ReadAnimationBudgetForce();
    CHECK(!force.interpolates && force.reducesWork);
}
#endif // !ROCKS_BUILD_RELEASE

} // namespace animation_budget_debug_tests_file
} // namespace rocks::test
