#include "AiDebuggerTestSupport.h"
#include "AiVariablesTestSupport.h"
#include "EqsRecordTestSupport.h"

#include <TestSupport/Test.h>

// 게임플레이 디버거의 EQS 항목의 시험이다(Docs/Design/AiRuntime 15.7.3절).
namespace rocks::eqs_test::debugger_category_file {

namespace {

using test::ai_debugger_test::DebuggerPanel;
using Shape = GameplayDebuggerShapeKind;

constexpr usize CycleKey = 0;
constexpr usize DetailsKey = 1;

constexpr Color WinnerColor(0, 255, 97);
constexpr Color OtherColor(0, 124, 44);
constexpr Color FailedColor(0, 0, 203, 153);
constexpr Color UntestedColor(124, 255, 255);
constexpr Color OddRow(0, 0, 0, 153);
constexpr Color EvenRow(0, 0, 102, 102);
constexpr Color LookedAtRow(51, 51, 0, 102);

// 시점은 원점에서 +X를 본다. 넷째가 정면이다.
const Vec3d FourPoints[] = {Vec3d(100.0, 100.0, 0.0), Vec3d(200.0, 100.0, 0.0),
                            Vec3d(-300.0, 0.0, 0.0), Vec3d(400.0, 0.0, 0.0)};
const float RankValues[] = {10.0f, 30.0f, 20.0f, 0.0f};

struct EqsPanel : RecordScene {
    void Collect() noexcept {
        panel.Collect(world.Current(), owner);
    }

    void Press(usize key) noexcept {
        panel.Press(world.Current(), owner, key);
    }

    Color Background(usize line) const noexcept {
        return panel.report.Texts().Lines()[line].background;
    }

    // location에 그린 점의 색이 color이고 글이 text인지다.
    bool Marks(const Vec3d& location, StringView text, Color color) const noexcept {
        const DebugTextLabel* const label = panel.LabelAt(location);
        const bool sameText = text.IsEmpty() ? label == nullptr
                                             : label != nullptr && label->color == Color::White() &&
                                                   panel.report.Texts().TextOf(*label) == text;
        for (const GameplayDebuggerShape& shape : panel.report.Shapes()) {
            if (shape.kind == Shape::Point && shape.location == location) {
                return sameText && shape.color == color;
            }
        }

        return false;
    }

    DebuggerPanel panel{"EQS"};
};

} // namespace

TEST(EqsDebugger_ShowsMissingParts) {
    test::AiVariables variables;
    EqsPanel p;
    REQUIRE(p.ready);
    p.Collect();
    CHECK(p.panel.LineCount() == 1 && p.panel.Says(0, "Queries: 0"));
    REQUIRE(variables.Run("ai.eqs.recorded_queries 0"));
    p.Collect();
    CHECK(p.panel.LineCount() == 1 &&
          p.panel.Says(0, "Queries are not recorded: ai.eqs.recorded_queries is 0"));
}

// EnvQueryManager가 없는 World다.
TEST(EqsDebugger_NeedsAManager) {
    test::ai_bt_run::bt_move_test::MoveFixture fixture;
    REQUIRE(fixture.Start());
    DebuggerPanel panel("EQS");
    panel.Collect(fixture.Current(), ObjectHandle());
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Query manager: none"));
}

// 목록이 비었을 때 누른 키는 버린다.
TEST(EqsDebugger_ForgetsKeysOfAnEmptyList) {
    EqsPanel p;
    REQUIRE(p.ready);
    const auto cover = p.Build(p.Query(556, "Cover", Span<const Vec3d>(FourPoints)));
    const auto attack = p.Build(p.Query(557, "Attack", Span<const Vec3d>(FourPoints)));
    REQUIRE(cover && attack);
    p.Press(CycleKey);
    p.Collect();
    REQUIRE(p.Run(cover, EnvQueryRunMode::AllMatching));
    REQUIRE(p.world.engine->RunFrame());
    REQUIRE(p.Run(attack, EnvQueryRunMode::AllMatching));
    p.Collect();
    CHECK(p.panel.RunColor(1, "Attack") == Color::Green());
    CHECK(p.panel.RunColor(2, "Cover") == Color(128, 128, 128));
}

// 목록은 이름 차례다. 고른 질의는 새 결과가 와도 그대로다.
TEST(EqsDebugger_KeepsTheShownQuery) {
    EqsPanel p;
    REQUIRE(p.ready);
    const auto cover = p.Build(p.Query(530, "Cover", Span<const Vec3d>(FourPoints)));
    const auto attack = p.Build(p.Query(531, "Attack", Span<const Vec3d>(FourPoints)));
    REQUIRE(cover && attack);
    const auto coverRun = p.Run(cover, EnvQueryRunMode::AllMatching);
    REQUIRE(coverRun);
    p.Collect();
    CHECK(p.panel.Says(0, "Queries: 1"));

    // 처음 보인 질의가 남는다.
    REQUIRE(p.world.engine->RunFrame());
    const auto attackRun = p.Run(attack, EnvQueryRunMode::AllMatching);
    REQUIRE(attackRun);
    p.Collect();
    CHECK(p.panel.Says(0, "Queries: 2, press [NumpadMultiply] to cycle"));
    CHECK(p.panel.Says(1, "[{}] Attack", attackRun->queryId));
    CHECK(p.panel.Says(2, "[{}] Cover", coverRun->queryId));
    CHECK(p.panel.RunColor(1, "Attack") == Color(128, 128, 128));
    CHECK(p.panel.RunColor(2, "Cover") == Color::Green());

    p.Press(CycleKey);
    p.Collect();
    CHECK(p.panel.RunColor(1, "Attack") == Color::Green());
    REQUIRE(p.world.engine->RunFrame());
    REQUIRE(p.Run(cover, EnvQueryRunMode::AllMatching));
    p.Collect();
    CHECK(p.panel.RunColor(1, "Attack") == Color::Green());
    p.Press(CycleKey);
    p.Collect();
    CHECK(p.panel.RunColor(2, "Cover") == Color::Green());

    // 대상이 바뀌면 가장 최근의 것부터다.
    REQUIRE(p.world.engine->RunFrame());
    REQUIRE(p.Run(attack, EnvQueryRunMode::AllMatching));
    p.panel.category->OnTargetChanged();
    p.Collect();
    CHECK(p.panel.RunColor(1, "Attack") == Color::Green());
    p.world.Manager().ClearTemplateCache();
    p.Collect();
    CHECK(p.panel.LineCount() == 1 && p.panel.Says(0, "Queries: 0"));
}

// 가장 최근의 다섯까지다. 보고 있는 질의는 오래돼도 남는다.
TEST(EqsDebugger_ListsTheNewestQueries) {
    constexpr usize Count = 7;
    constexpr usize Listed = 5;
    const StringView names[Count] = {"Q0", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6"};
    EqsPanel p;
    REQUIRE(p.ready);
    SharedPtr<const EnvQueryTemplate> queries[Count];
    const auto run = [&](usize index) noexcept {
        return p.world.engine->RunFrame() && p.Run(queries[index], EnvQueryRunMode::AllMatching);
    };
    for (usize index = 0; index < Count; ++index) {
        queries[index] = p.Build(p.Query(540 + index, names[index], Span<const Vec3d>(FourPoints)));
        REQUIRE(queries[index] && run(index));
    }

    const auto lists = [&](const StringView(&wanted)[Listed], StringView shown) noexcept {
        p.Collect();
        bool same = p.panel.Says(0, "Queries: 5, press [NumpadMultiply] to cycle");
        for (usize index = 0; index < Listed; ++index) {
            const Color color = wanted[index] == shown ? Color::Green() : Color(128, 128, 128);
            same = same && p.panel.RunColor(1 + index, wanted[index]) == color;
        }

        return same;
    };
    CHECK(lists({"Q2", "Q3", "Q4", "Q5", "Q6"}, "Q6"));
    p.Press(CycleKey);
    CHECK(lists({"Q2", "Q3", "Q4", "Q5", "Q6"}, "Q2"));
    REQUIRE(run(0) && run(1));
    CHECK(lists({"Q0", "Q1", "Q2", "Q5", "Q6"}, "Q2"));
}

// 대상이 Pawn이면 Controller가 주인인 질의도 보인다.
TEST(EqsDebugger_ShowsQueriesOfTheController) {
    EqsPanel p;
    REQUIRE(p.ready);
    World& world = p.world.Current();
    const auto pawn = world.SpawnActor<Pawn>();
    const auto controller = world.SpawnActor<AiController>();
    REQUIRE(pawn && controller);
    REQUIRE(world.With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));
    const auto query = p.Build(p.Query(550, "Cover", Span<const Vec3d>(FourPoints)));
    REQUIRE(p.world.RunInstant(query, controller.Value(), EnvQueryRunMode::AllMatching));
    p.panel.Collect(world, pawn.Value());
    CHECK(p.panel.Says(0, "Queries: 1"));
    REQUIRE(p.world.RunInstant(query, pawn.Value(), EnvQueryRunMode::AllMatching));
    p.panel.Collect(world, pawn.Value());
    CHECK(p.panel.Says(0, "Queries: 2, press [NumpadMultiply] to cycle"));
    p.panel.Collect(world, controller.Value());
    CHECK(p.panel.Says(0, "Queries: 1"));
}

// 하나를 고르는 질의다. 정면의 item은 걸러졌다.
TEST(EqsDebugger_ExplainsADiscardedItem) {
    EqsPanel p;
    REQUIRE(p.ready);
    const ObjectHandle query = p.Query(551, "Cover", Span<const Vec3d>(FourPoints));
    auto* const test =
        p.AddTest(query, EnvTestPurpose::FilterAndScore, Span<const float>(RankValues));
    REQUIRE(test != nullptr);
    test->filterType = EnvTestFilterType::Minimum;
    test->floatValueMin.defaultValue = 5.0f;
    const auto built = p.Build(query);
    const auto result = p.Run(built, EnvQueryRunMode::SingleResult);
    REQUIRE(result);
    REQUIRE(p.world.engine->RunFrame());
    p.Collect();
    const EnvQueryTemplate::Option& option = built->Options()[0];
    const StringView testName = option.tests[0]->NodeName();
    const auto records = p.RecordsOf(p.owner);
    REQUIRE(records.Size() == 1);
    CHECK(p.panel.Says(1, "[{}] Cover", result->queryId));
    CHECK(p.panel.Says(2, ""));
    CHECK(p.panel.Says(3, "Finished: {:.2f} ({:.2f} s ago), picks the best item", records[0]->time,
                       FrameSeconds));
    CHECK(p.panel.Says(4, "Options: [{}] ", option.generator->NodeName()));
    CHECK(p.panel.RunColor(4, option.generator->NodeName()) == Color::Green());
    CHECK(p.panel.Says(5,
                       "Selected item 3 ((X=400,Y=0,Z=0)) failed test 0: {} (at least 5.00, "
                       "prefer greater [x1.00])",
                       testName));
    CHECK(p.panel.Says(6, "Value: 0.00"));
    CHECK(p.panel.Says(7, "Details: on, press [NumpadDivide] to toggle"));
    CHECK(p.panel.Says(8, "Valid items: 3ScoreTest 0"));
    CHECK(p.panel.LineCount() == 13);

    CHECK(p.panel.CountShapes(Shape::Point) == 5 && p.panel.CountShapes(Shape::Cone) == 1);
    CHECK(p.Marks(FourPoints[1], "Winner 1.00", WinnerColor));
    CHECK(p.Marks(FourPoints[2], "0.67", OtherColor));
    CHECK(p.Marks(FourPoints[0], "0.33", OtherColor));
    StringBuilder<> failedText(p.world.allocator);
    failedText.AppendFormat("{}(0)", testName);
    CHECK(p.Marks(FourPoints[3], failedText.View(), FailedColor));
    const GameplayDebuggerShape* const cone = p.panel.Shape(Shape::Cone, 0);
    REQUIRE(cone != nullptr);
    CHECK(cone->location == FourPoints[3] && cone->color == Color::Red());
}

// 표의 줄이다. 건너뛴 값은 SKIP이고 점수가 0이면 어둡다.
TEST(EqsDebugger_ShowsTheTable) {
    EqsPanel p;
    REQUIRE(p.ready);
    const ObjectHandle query = p.Query(552, "Cover", Span<const Vec3d>(FourPoints));
    auto* const ranks = p.AddTest(query, EnvTestPurpose::Score, Span<const float>(RankValues));
    REQUIRE(ranks != nullptr);
    const int32 skipFirst[] = {1};
    REQUIRE(ranks->forceStates.TryAppend(Span<const int32>(skipFirst)));
    // 모두 통과하고 점수가 없는 시험은 열이 없다.
    auto* const gate = p.AddTest(query, EnvTestPurpose::Filter, Span<const float>(RankValues));
    REQUIRE(gate != nullptr);
    gate->filterType = EnvTestFilterType::Minimum;
    const auto built = p.Build(query);
    REQUIRE(p.Run(built, EnvQueryRunMode::AllMatching));
    p.Collect();
    const usize first = p.panel.FindLine("Valid items: ") + 1;
    const usize rank = built->Options()[0].Order(EnvQueryRunMode::AllMatching)[0] == 0 ? 0 : 1;
    CHECK(p.panel.Says(first - 1, "Valid items: 4ScoreTest {}", rank));
    CHECK(p.panel.Says(first, "[0] (X=200,Y=100,Z=0)1.001.00 30.00"));
    CHECK(p.panel.Says(first + 1, "[1] (X=-300,Y=0,Z=0)0.670.67 20.00"));
    CHECK(p.panel.FindLine("Selected item: 2") == first - 3);
    CHECK(p.panel.Says(first + 2, "[2] (X=400,Y=0,Z=0)0.000.00 0.00"));
    CHECK(p.panel.Says(first + 3, "[3] (X=100,Y=100,Z=0)0.000.00 SKIP"));
    CHECK(p.panel.RunColor(first, "30.00") == Color(192, 192, 192));
    CHECK(p.panel.RunColor(first + 3, "SKIP") == Color(96, 96, 96));
    CHECK(p.Background(first - 1) == OddRow && p.Background(first) == EvenRow);
    CHECK(p.Background(first + 1) == OddRow && p.Background(first + 2) == LookedAtRow);
    CHECK(p.panel.LineCount() == first + 5);
    CHECK(p.panel.FindLine("Test ") == first + 4);
    const auto bars = p.panel.report.Texts().BarsOf(p.panel.report.Texts().Lines()[first + 1]);
    REQUIRE(bars.Size() == 1);
    CHECK(Near(bars[0].fraction, 2.0f / 3.0f) && bars[0].x == 312.0f && bars[0].width == 48.0f);

    // 점수가 높을수록 초록이다.
    CHECK(p.Marks(FourPoints[1], "1.00", Color::Green()));
    CHECK(p.Marks(FourPoints[3], "0.00", Color::Red()));

    p.Press(DetailsKey);
    p.Collect();
    CHECK(p.panel.LineCount() == first - 1);
    CHECK(p.panel.Says(first - 2, "Details: off, press [NumpadDivide] to toggle"));
}

// 열 줄까지다. 보고 있는 item이 뒤에 있으면 마지막 줄에 온다.
TEST(EqsDebugger_KeepsTheLookedAtRow) {
    constexpr usize Count = 12;
    EqsPanel p;
    REQUIRE(p.ready);
    Vec3d points[Count];
    float values[Count];
    for (usize index = 0; index < Count; ++index) {
        points[index] = Vec3d(100.0, 100.0 + static_cast<double>(index), 0.0);
        values[index] = static_cast<float>(Count - index);
    }

    points[Count - 1].y = 0.0;
    const ObjectHandle query = p.Query(553, "Cover", Span<const Vec3d>(points));
    REQUIRE(p.AddTest(query, EnvTestPurpose::Score, Span<const float>(values)) != nullptr);
    REQUIRE(p.Run(p.Build(query), EnvQueryRunMode::AllMatching));
    p.Collect();
    const usize first = p.panel.FindLine("Valid items: 12") + 1;
    CHECK(p.panel.FindLine("[8] ") == first + 8);
    CHECK(p.panel.FindLine("[11] ") == first + 9);
    CHECK(p.Background(first + 9) == LookedAtRow);
    CHECK(p.panel.FindLine("Test ") == first + 10);
}

// 그리는 수의 상한과, 시험이 없는 질의다.
TEST(EqsDebugger_LimitsDrawnItems) {
    constexpr usize Count = 2100;
    EqsPanel p;
    REQUIRE(p.ready);
    Array<Vec3d> points(p.world.allocator);
    REQUIRE(points.TryResize(Count));
    for (usize index = 0; index < Count; ++index) {
        points[index] = Vec3d(-100.0, static_cast<double>(index), 0.0);
    }

    REQUIRE(p.Run(p.Build(p.Query(554, "Cover", points.View())), EnvQueryRunMode::AllMatching));
    p.Collect();
    CHECK(p.panel.FindLine("Drawing 2048 of 2100 items") != p.panel.LineCount());
    // 모두 시점 뒤라 보고 있는 item이 없다.
    CHECK(p.panel.FindLine("Selected item") == p.panel.LineCount());
    CHECK(p.panel.CountShapes(Shape::Point) == 2048 && p.panel.CountShapes(Shape::Cone) == 0);
    CHECK(p.panel.Shape(Shape::Point, 0)->color == UntestedColor);
    CHECK(p.panel.report.Texts().Labels().IsEmpty());
    CHECK(p.panel.FindLine("Valid items: 2100Score") != p.panel.LineCount());
}

// 방향 item은 자리가 없다. 걸러진 것뿐인 질의에는 표의 줄이 없다.
TEST(EqsDebugger_SkipsItemsWithoutAPlace) {
    EqsPanel p;
    REQUIRE(p.ready);
    const ObjectHandle query = p.scene.Query(555, "Aim");
    const ObjectHandle generator = p.scene.Points(query, Span<const Vec3d>(FourPoints));
    p.scene.Get<ai_fixture::TestEqsGenerator>(generator)->directions = true;
    p.option = p.scene.AddOption(query, generator);
    auto* const gate = p.AddTest(query, EnvTestPurpose::Filter, Span<const float>(RankValues));
    REQUIRE(gate != nullptr);
    gate->filterType = EnvTestFilterType::Minimum;
    gate->floatValueMin.defaultValue = 100.0f;
    REQUIRE(p.Run(p.Build(query), EnvQueryRunMode::AllMatching));
    p.Collect();
    CHECK(p.panel.report.Shapes().IsEmpty());
    CHECK(p.panel.FindLine("Selected item") == p.panel.LineCount());
    CHECK(p.panel.Says(p.panel.LineCount() - 1, "Valid items: 0"));
}

} // namespace rocks::eqs_test::debugger_category_file
