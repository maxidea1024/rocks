#include "../Private/DrawReport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Debug/LineBatcher.h>

// 디버거 보고서 시험이다(Docs/Design/GameplayDebugger 3.1절).
namespace rocks::test::gameplay_debugger_report_tests_file {

namespace {

const Vec3d Here(100.0, 200.0, 300.0);

bool IsRun(const DebugTextBatch& texts, usize line, usize run, StringView text,
           Color color) noexcept {
    if (line >= texts.Lines().Size() || run >= texts.Lines()[line].runCount) {
        return false;
    }

    const DebugTextRun& found = texts.RunsOf(texts.Lines()[line])[run];
    return texts.TextOf(found) == text && found.color == color;
}

} // namespace

// 값은 종류마다 정한 모양으로 쓰고, 이름표와 값은 색이 다르다.
TEST(GameplayDebuggerReport_WritesValues) {
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    String owned(allocator);
    REQUIRE(owned.TryAssign("Guard"));
    report.Line().Text("Name: ").Value(owned).Text(" ").Value("literal");
    report.Line().Value(true).Value(false).Value(-3).Value(7u);
    report.Line().Value(1.005f).Value(2.0).Value(Vec3d(1.0, -2.5, 0.125));
    report.Line().Colored(Color::Red(), StringView("alarm"));
    report.Line();

    const DebugTextBatch& texts = report.Texts();
    REQUIRE(texts.Lines().Size() == 5);
    CHECK(IsRun(texts, 0, 0, "Name: ", Color::White()));
    CHECK(IsRun(texts, 0, 1, "Guard", Color::Yellow()));
    CHECK(IsRun(texts, 0, 3, "literal", Color::Yellow()));
    CHECK(IsRun(texts, 1, 0, "true", Color::Yellow()));
    CHECK(IsRun(texts, 1, 1, "false", Color::Yellow()));
    CHECK(IsRun(texts, 1, 2, "-3", Color::Yellow()) && IsRun(texts, 1, 3, "7", Color::Yellow()));
    CHECK(IsRun(texts, 2, 1, "2.00", Color::Yellow()));
    CHECK(IsRun(texts, 2, 2, "(1.00, -2.50, 0.12)", Color::Yellow()));
    CHECK(IsRun(texts, 3, 0, "alarm", Color::Red()));
    CHECK(texts.Lines()[4].runCount == 0);
    CHECK(!report.IsIncomplete() && report.Shapes().IsEmpty());
}

// 긴 글은 잘리지 않는다. 칸, 바탕, 막대는 디버그 글자의 것 그대로다.
TEST(GameplayDebuggerReport_PlacesRuns) {
    constexpr usize LongBytes = 1000;
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    String longText(allocator);
    for (usize index = 0; index < LongBytes; ++index) {
        REQUIRE(longText.TryAppend("x"));
    }

    report.Line().Text(longText).At(312.0f).Value(1).Text("after");
    report.Line().Background(Color::Black()).Text("a").Bar(5.0f, 50.0f, 0.5f, Color::Green());
    const DebugTextBatch& texts = report.Texts();
    REQUIRE(texts.Lines().Size() == 2 && texts.Lines()[0].runCount == 3);
    CHECK(texts.TextOf(texts.RunsOf(texts.Lines()[0])[0]).ByteCount() == LongBytes);
    CHECK(texts.RunsOf(texts.Lines()[0])[1].x == 312.0f);
    CHECK(texts.RunsOf(texts.Lines()[0])[2].x == DebugTextRunFollows);
    CHECK(texts.Lines()[1].background == Color::Black());
    REQUIRE(texts.Lines()[1].barCount == 1);
    CHECK(texts.BarsOf(texts.Lines()[1])[0].fraction == 0.5f);
}

// 도형은 종류마다 선이나 면을 내고, 글은 가운데에 도형의 색으로 뜬다.
TEST(GameplayDebuggerReport_DrawsShapes) {
    const Vec3d There = Here + Vec3d(100.0, 0.0, 0.0);
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    LineBatcher lines(allocator);
    const auto drawn = [&]() noexcept {
        REQUIRE(report.Shapes().Size() == 1);
        lines.Flush();
        detail::DrawShapes(report, lines);
        report.Clear();
    };

    report.AddSegment(Here, There, Color::Red(), "middle");
    REQUIRE(report.Texts().Labels().Size() == 1);
    const DebugTextLabel middle = report.Texts().Labels()[0];
    CHECK(middle.location == Here + Vec3d(50.0, 0.0, 0.0) && middle.color == Color::Red());
    CHECK(report.Texts().TextOf(middle) == "middle");
    drawn();
    REQUIRE(lines.Lines().Size() == 1);
    CHECK(lines.Lines()[0].start == Here && lines.Lines()[0].end == There);
    CHECK(lines.Lines()[0].color == Color::Red());
    CHECK(lines.Lines()[0].depthGroup == DebugDepthGroup::World);

    report.AddArrow(Here, There, Color::Red());
    CHECK(report.Texts().Labels().IsEmpty());
    drawn();
    CHECK(lines.Lines().Size() == 3 && lines.Lines()[0].end == There);

    report.AddBox(Here, Vec3d(10.0, 20.0, 30.0), Quatd::Identity(), Color::Red());
    drawn();
    CHECK(lines.Lines().Size() == 12);

    // 원의 점은 모두 중심에서 반지름만큼 떨어져 법선에 수직이다.
    report.AddCircle(Here, Vec3d(0.0, 0.0, 5.0), 40.0f, Color::Red());
    drawn();
    REQUIRE(lines.Lines().Size() == 32);
    for (const BatchedLine& line : lines.Lines()) {
        CHECK(math::Abs((line.start - Here).Length() - 40.0) < 1.0e-6);
        CHECK(math::Abs(line.start.z - Here.z) < 1.0e-6);
    }

    // 점은 꽉 찬 구다. 많이 그려도 선의 상한에 닿지 않는다.
    report.AddPoint(Here, 25.0f, Color::Green());
    drawn();
    REQUIRE(lines.Lines().IsEmpty() && lines.Triangles().Size() == 20);
    for (const BatchedTriangle& triangle : lines.Triangles()) {
        CHECK(math::Abs((triangle.a - Here).Length() - 25.0) < 1.0e-6);
        CHECK(triangle.color == Color::Green());
        CHECK(triangle.depthGroup == DebugDepthGroup::World);
    }

    for (int32 kind = 0; kind < 3; ++kind) {
        switch (kind) {
        case 0:
            report.AddCylinder(Here, 25.0f, 50.0f, Color::Green());
            break;

        case 1:
            report.AddCapsule(Here, 25.0f, 50.0f, Quatd::Identity(), Color::Green());
            break;

        default:
            report.AddCone(Here, Vec3d(0.0, 2.0, 0.0), 50.0f, Color::Green());
            break;
        }

        drawn();
        REQUIRE(!lines.Lines().IsEmpty());
        // 어느 도형도 가운데에서 60 cm를 넘지 않는다.
        for (const BatchedLine& line : lines.Lines()) {
            CHECK((line.start - Here).Length() < 60.0 && line.color == Color::Green());
        }
    }
}

// 다각형은 꼭짓점을 복사하고 부채꼴로 나눈다.
TEST(GameplayDebuggerReport_FillsPolygons) {
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), Vec3d(10.0, 10.0, 0.0),
                       Vec3d(0.0, 10.0, 0.0)};
    report.AddPolygon(Span<const Vec3d>(corners, 2), Color::Blue(), "line");
    CHECK(report.IsEmpty() && !report.IsIncomplete());
    report.AddPolygon(corners, Color::Blue(), "square");
    report.AddPolygon(Span<const Vec3d>(corners, 3), Color::Blue());
    corners[0] = Here;
    REQUIRE(report.Shapes().Size() == 2);
    REQUIRE(report.VerticesOf(report.Shapes()[0]).Size() == 4);
    CHECK(report.VerticesOf(report.Shapes()[0])[0] == Vec3d());
    CHECK(report.VerticesOf(report.Shapes()[1]).Size() == 3);
    REQUIRE(report.Texts().Labels().Size() == 1);
    CHECK(report.Texts().Labels()[0].location == Vec3d(5.0, 5.0, 0.0));
    LineBatcher lines(allocator);
    detail::DrawShapes(report, lines);
    REQUIRE(lines.Triangles().Size() == 3);
    CHECK(lines.Triangles()[1].b == Vec3d(10.0, 10.0, 0.0));
}

// 그릴 수 없는 값은 도형도 글도 넣지 않는다.
TEST(GameplayDebuggerReport_SkipsBadShapes) {
    constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
    const Vec3d Bad(NotANumber, 0.0, 0.0);
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    report.AddPoint(Bad, 10.0f, Color::Red(), "text");
    report.AddPoint(Here, 0.0f, Color::Red(), "text");
    report.AddPoint(Here, NotANumber, Color::Red(), "text");
    report.AddSegment(Here, Bad, Color::Red(), "text");
    report.AddArrow(Bad, Here, Color::Red(), "text");
    report.AddBox(Here, Bad, Quatd::Identity(), Color::Red(), "text");
    report.AddCylinder(Here, 10.0f, 0.0f, Color::Red(), "text");
    report.AddCapsule(Here, -1.0f, 10.0f, Quatd::Identity(), Color::Red(), "text");
    report.AddCone(Here, Vec3d(), 10.0f, Color::Red(), "text");
    report.AddCircle(Here, Vec3d(), 10.0f, Color::Red(), "text");
    const Vec3d corners[] = {Here, Bad, Vec3d()};
    report.AddPolygon(corners, Color::Red(), "text");
    report.AddLabel(Bad, "text", Color::Red());
    CHECK(report.IsEmpty() && !report.IsIncomplete());
    report.AddLabelAbove(Here, "name", Color::Red());
    REQUIRE(report.Texts().Labels().Size() == 1);
    CHECK(report.Texts().Labels()[0].anchor == DebugTextAnchor::BottomCenter);
}

// 넘친 도형은 넣지 않고 알린다. 비우면 다시 넣을 수 있다.
TEST(GameplayDebuggerReport_LimitsShapes) {
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    for (usize index = 0; index < GameplayDebuggerMaxShapes; ++index) {
        report.AddSegment(Here, Vec3d(), Color::Red());
    }

    CHECK(report.Shapes().Size() == GameplayDebuggerMaxShapes && !report.IsIncomplete());
    report.AddSegment(Here, Vec3d(), Color::Red(), "text");
    CHECK(report.IsIncomplete() && report.Shapes().Size() == GameplayDebuggerMaxShapes);
    CHECK(report.Texts().Labels().IsEmpty());
    const Vec3d corners[] = {Vec3d(), Here, Vec3d(1.0, 0.0, 0.0)};
    report.AddPolygon(corners, Color::Red());
    CHECK(report.Shapes().Size() == GameplayDebuggerMaxShapes);
    report.Clear();
    CHECK(report.IsEmpty() && !report.IsIncomplete());
    report.AddPolygon(corners, Color::Red());
    CHECK(report.Shapes().Size() == 1 && !report.IsIncomplete());
}

// 어느 할당이 실패해도 넣은 것까지 남고, 다시 채우면 모두 들어간다.
TEST(GameplayDebuggerReport_RecoversFromAllocationFailure) {
    constexpr uint64 MaxAttempts = 64;
    SystemAllocator system;
    uint64 failures = 0;
    bool finished = false;
    const auto fill = [](GameplayDebuggerReport& report) noexcept {
        const Vec3d corners[] = {Vec3d(), Here, Vec3d(1.0, 0.0, 0.0)};
        report.Line().Text("a").Value(1);
        report.AddPolygon(corners, Color::Red(), "b");
        report.AddPoint(Here, 1.0f, Color::Red());
    };
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        NFailAllocator failing(system);
        GameplayDebuggerReport report(failing);
        failing.FailOnAttempt(attempt);
        fill(report);
        finished = !report.IsIncomplete();
        failures += finished ? 0 : 1;
        failing.DisableFailure();
        report.Clear();
        fill(report);
        CHECK(!report.IsIncomplete() && report.Shapes().Size() == 2);
        CHECK(report.Texts().Lines().Size() == 1 && report.Texts().Labels().Size() == 1);
    }

    CHECK(finished && failures > 0);
}

// 마지막 줄 뒤에 남은 빈 단도 옆 단의 폭을 정한다. 묶음이 끝난 뒤의 줄에는 붙지 않는다.
TEST(GameplayDebuggerReport_AppendsTrailingColumns) {
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    report.BeginColumns(0.0f);
    report.Line().Text("left");
    report.BeginColumn(300.0f);
    report.EndColumns();
    report.Line().Text("tail");
    report.BeginColumns(0.0f);
    report.Line().Text("last");
    report.BeginColumn(400.0f);
    DebugTextBatch out(allocator);
    detail::AppendTexts(report.Texts(), out);
    REQUIRE(out.Lines().Size() == 3);
    const Span<const DebugTextColumn> columns = out.Columns();
    const uint32 left = out.Lines()[0].column;
    const uint32 tail = out.Lines()[1].column;
    const uint32 last = out.Lines()[2].column;
    REQUIRE(tail == left + 2 && columns.Size() == last + 2);
    CHECK(columns[left + 1].x == 300.0f && columns[left + 1].group == columns[left].group);
    CHECK(columns[tail].group != columns[left].group);
    CHECK(columns[last + 1].x == 400.0f && columns[last + 1].group == columns[last].group);
}

// 화면으로 옮긴 줄은 모두 단에 든다. 항목이 나눈 단은 자리와 묶음이 그대로다.
TEST(GameplayDebuggerReport_AppendsTexts) {
    SystemAllocator allocator;
    GameplayDebuggerReport report(allocator);
    report.Line().Text("head").At(50.0f).Value(1);
    report.BeginColumns(0.0f);
    report.Line().Text("left");
    // 줄이 없는 단도 옆 단의 폭을 정하므로 옮긴다.
    report.BeginColumn(300.0f);
    report.BeginColumn(600.0f);
    report.Line().Background(Color::Black()).Text("right").Bar(0.0f, 5.0f, 1.0f, Color::Red());
    report.EndColumns();
    report.Line().Text("tail");
    report.AddLabelAbove(Here, "name", Color::Green());

    DebugTextBatch out(allocator);
    out.AddLine("before");
    detail::AppendTexts(report.Texts(), out);
    out.AddLine("after");
    REQUIRE(out.Lines().Size() == 6);
    CHECK(IsRun(out, 1, 0, "head", Color::White()) && IsRun(out, 1, 1, "1", Color::Yellow()));
    CHECK(out.RunsOf(out.Lines()[1])[1].x == 50.0f);
    CHECK(IsRun(out, 3, 0, "right", Color::White()));
    CHECK(out.Lines()[3].background == Color::Black() && out.Lines()[3].barCount == 1);
    CHECK(out.Lines()[0].column == DebugTextNoColumn && out.Lines()[5].column == DebugTextNoColumn);
    const Span<const DebugTextColumn> columns = out.Columns();
    REQUIRE(columns.Size() == 5);
    CHECK(out.Lines()[1].column == 0 && out.Lines()[2].column == 1);
    CHECK(out.Lines()[3].column == 3 && out.Lines()[4].column == 4);
    CHECK(columns[1].x == 0.0f && columns[2].x == 300.0f && columns[3].x == 600.0f);
    CHECK(columns[1].group == columns[2].group && columns[2].group == columns[3].group);
    CHECK(columns[0].group != columns[1].group && columns[3].group != columns[4].group);
    REQUIRE(out.Labels().Size() == 1);
    CHECK(out.Labels()[0].anchor == DebugTextAnchor::BottomCenter);
    CHECK(out.TextOf(out.Labels()[0]) == "name");
}

} // namespace rocks::test::gameplay_debugger_report_tests_file
