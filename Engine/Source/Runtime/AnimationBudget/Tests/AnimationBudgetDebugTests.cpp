// 디버그 표시와 억지로 정한 간격의 시험이다(Docs/Design/AnimationBudget 4장).
#include "../Private/AnimationBudgetDebugText.h"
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
    crowd.Step(5);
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

} // namespace animation_budget_debug_tests_file
} // namespace rocks::test
