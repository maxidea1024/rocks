#include "GraphCanvasTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireActivity.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 도는 그래프의 값을 보이는 부분의 시험이다(Docs/Design/AudioSystem 3.60b.5절): 핀 툴팁(글, 다시
// 묻기, 핀이 바뀔 때 다시 열기, 빈 글, 떼기), 연결선 띠의 점, 값 연결선의 색, 화면 밖 연결선.
using namespace rocks;

namespace graph_canvas_activity_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphWireActivity;
using editor::GraphWireActivityKind;
using editor::GraphWireActivitySource;
using editor::GraphWireLook;
using editor::GraphWireRibbon;
using editor::test::CanvasBench;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr double TipDelay = 0.5;
constexpr float Thickness = 2.0f;
constexpr float Range = 7.0f;
constexpr Vec2 Origin{10.0f, 20.0f};

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

bool Near(Vec2 actual, Vec2 expected) noexcept {
    return Near(actual.x, expected.x) && Near(actual.y, expected.y);
}

bool Near(LinearColor actual, LinearColor expected) noexcept {
    return Near(actual.r, expected.r) && Near(actual.g, expected.g) && Near(actual.b, expected.b) &&
           Near(actual.a, expected.a);
}

// node의 direction 핀 key 위젯 가운데(패널)다. 없으면 (-1, -1)이다.
Vec2 PinPoint(const GraphCanvas& canvas, Guid node, PinDirection direction, Name key) noexcept {
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    if (element == nullptr) {
        return {-1, -1};
    }

    const bool input = direction == PinDirection::Input;
    const auto& pins = input ? element->Content().inputs : element->Content().outputs;
    const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
    for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
        if (pins[index].key == key) {
            return canvas.View().GraphToPanel(element->GraphPosition() +
                                              rows[index].widget.Center());
        }
    }

    return {-1, -1};
}

struct TipBench : CanvasBench {
    bool Start() noexcept {
        if (!Make() || !app.SetToolTipTiming(TipDelay, 0.0)) {
            return false;
        }

        canvas->SetPinToolTipSource(
            GraphCanvas::PinToolTipSource::CreateLambda([this](const GraphPinRef& pin) noexcept {
                return Text::FromValue(pin.direction == PinDirection::Output ? output : input);
            }));
        return Frame(0.0);
    }

    bool Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return Paint();
    }

    bool MoveTo(Vec2 at) noexcept {
        return Pointer(ui::PointerEventType::Move, at, input::MouseButton::Left) && Frame(0.0);
    }

    // 툴팁이 열릴 만큼 기다린다.
    bool Wait() noexcept {
        return Frame(TipDelay * 2.0) && Frame(0.0);
    }

    bool IsOpen() const noexcept {
        return app.IsToolTipOpen(0);
    }

    StringView output = "Level 1";
    StringView input = "Input";
};

struct WireProbe {
    GraphEdge edge;
    GraphWireActivity activity;
    uint32 asked = 0;
};

} // namespace

// 포인터가 있는 핀의 글을 띄운다. 다시 물어도 닫히지 않고, 다른 핀으로 가면 닫고 지연부터 센다.
// 글이 비었거나 처리기를 떼면 툴팁이 없다.
TEST(GraphView_CanvasPinToolTips) {
    TipBench bench;
    TestEnv& env = bench.env;
    REQUIRE(bench.Start());
    GraphCanvas& canvas = *bench.canvas;
    // 겹치지 않는 노드 하나를 크게 본다.
    REQUIRE(canvas.JumpToNode(SampleAdd));
    REQUIRE(bench.Frame(0.0));
    const Vec2 output = PinPoint(canvas, SampleAdd, PinDirection::Output, env.pinResult);
    const Vec2 input = PinPoint(canvas, SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(output.x >= 0 && input.x >= 0);
    CHECK(!canvas.HasToolTip());
    REQUIRE(bench.MoveTo(output));
    REQUIRE(canvas.HoveredPin());
    CHECK(canvas.HasToolTip() && !bench.IsOpen());
    REQUIRE(bench.Wait());
    CHECK(bench.IsOpen() && bench.shaper->LastText() == "Level 1");

    bench.output = "Level 2";
    canvas.RefreshPinToolTip();
    CHECK(bench.shaper->LastText() == "Level 2");
    // 같은 글이면 다시 짓지 않는다.
    const uint32 shapes = bench.shaper->ShapeCount();
    canvas.RefreshPinToolTip();
    CHECK(bench.shaper->ShapeCount() == shapes);
    REQUIRE(bench.Frame(0.0));
    CHECK(bench.IsOpen());

    REQUIRE(bench.MoveTo(input));
    REQUIRE(canvas.HoveredPin());
    CHECK(!bench.IsOpen());
    REQUIRE(bench.Wait());
    CHECK(bench.IsOpen() && bench.shaper->LastText() == "Input");

    // 핀을 벗어나면 닫힌다. 다시 묻는 것은 할 일이 없다.
    REQUIRE(bench.MoveTo({1.0f, 1.0f}));
    REQUIRE(!canvas.HoveredPin());
    canvas.RefreshPinToolTip();
    REQUIRE(bench.Wait());
    CHECK(!canvas.HasToolTip() && !bench.IsOpen());

    bench.input = "";
    REQUIRE(bench.MoveTo(input));
    REQUIRE(bench.Wait());
    CHECK(canvas.HoveredPin() && !canvas.HasToolTip() && !bench.IsOpen());
    canvas.RefreshPinToolTip();
    CHECK(!canvas.HasToolTip());
    // 머무는 동안 글이 생기면 포인터를 떼지 않아도 뜬다.
    bench.input = "Later";
    canvas.RefreshPinToolTip();
    // 다음 프레임이 멈춘 포인터의 자리를 다시 찾고, 거기서부터 지연을 센다.
    REQUIRE(bench.Frame(0.0) && bench.Wait());
    CHECK(bench.IsOpen() && bench.shaper->LastText() == "Later");

    REQUIRE(bench.MoveTo(output));
    REQUIRE(bench.Wait());
    CHECK(bench.IsOpen());
    canvas.SetPinToolTipSource({});
    REQUIRE(bench.Frame(0.0));
    CHECK(!canvas.HasToolTip() && !bench.IsOpen());
}

// 다른 노드의 진단이 바뀌어 노드를 다시 채워도 읽던 핀 툴팁은 그대로다.
TEST(GraphView_CanvasPinToolTipSurvivesUpdates) {
    TipBench bench;
    REQUIRE(bench.Start());
    GraphCanvas& canvas = *bench.canvas;
    REQUIRE(canvas.JumpToNode(SampleAdd) && bench.Frame(0.0));
    REQUIRE(bench.MoveTo(PinPoint(canvas, SampleAdd, PinDirection::Output, bench.env.pinResult)));
    REQUIRE(bench.Wait() && canvas.HoveredPin() && bench.IsOpen());

    GraphDiagnostic diagnostic(bench.env.allocator);
    diagnostic.graph = SampleMain;
    diagnostic.node = SampleParamA;
    diagnostic.severity = GraphDiagnosticSeverity::Warning;
    REQUIRE(diagnostic.message.TryAppend("Unused"));
    REQUIRE(canvas.SetDiagnostics(Span<const GraphDiagnostic>(&diagnostic, 1)));
    REQUIRE(bench.Frame(0.0));
    CHECK(canvas.HoveredPin() && bench.IsOpen());
}

// 곧은 선의 띠: 가장자리는 굵기에서 가장자리 선의 두께를 뺀 자리다. 크기는 출력 쪽 첫 칸에서 입력
// 쪽 마지막 칸까지 고르게 펴진다.
TEST(GraphView_WireRibbonStraight) {
    SystemAllocator allocator;
    GraphWireRibbon ribbon(allocator);
    const Vec2 line[] = {{0.0f, 0.0f}, {300.0f, 0.0f}};
    const float loud[] = {1.0f, 1.0f};
    REQUIRE(editor::BuildWireRibbon(line, Origin, loud, Thickness, Range, ribbon));
    CHECK(ribbon.peak == 1.0f);
    REQUIRE(ribbon.upper.Size() == 101 && ribbon.lower.Size() == 101);
    CHECK(ribbon.triangles.Size() == 600);
    CHECK(Near(ribbon.upper[0], {10.0f, 16.0f}) && Near(ribbon.lower[0], {10.0f, 24.0f}));
    CHECK(Near(ribbon.upper[100], {310.0f, 16.0f}) && Near(ribbon.lower[100], {310.0f, 24.0f}));

    const float falling[] = {1.0f, 0.0f};
    REQUIRE(editor::BuildWireRibbon(line, Origin, falling, Thickness, Range, ribbon));
    CHECK(Near(ribbon.upper[0], {10.0f, 16.0f}));
    CHECK(Near(ribbon.upper[50], {160.0f, 17.75f}) && Near(ribbon.lower[50], {160.0f, 22.25f}));
    CHECK(Near(ribbon.upper[100], {310.0f, 19.5f}) && Near(ribbon.lower[100], {310.0f, 20.5f}));

    // 칸이 하나여도, 굵기가 가장자리 선보다 가늘어도 된다.
    const float one[] = {4.0f};
    REQUIRE(editor::BuildWireRibbon(line, Origin, one, 0.5f, 0.0f, ribbon));
    CHECK(ribbon.peak == 1.0f && Near(ribbon.upper[100], ribbon.lower[100]));
}

// 꺾인 선, 겹친 점, 긴 선의 칸 수 상한이다.
TEST(GraphView_WireRibbonShapes) {
    SystemAllocator allocator;
    GraphWireRibbon ribbon(allocator);
    const float loud[] = {1.0f, 1.0f};
    const Vec2 bent[] = {{0.0f, 0.0f}, {0.0f, 0.0f}, {30.0f, 0.0f}, {30.0f, 0.0f}, {30.0f, 30.0f}};
    REQUIRE(editor::BuildWireRibbon(bent, {}, loud, Thickness, Range, ribbon));
    REQUIRE(ribbon.upper.Size() == 21);
    CHECK(Near(ribbon.upper[0], {0.0f, -4.0f}) && Near(ribbon.lower[0], {0.0f, 4.0f}));
    CHECK(Near(ribbon.upper[20], {34.0f, 30.0f}) && Near(ribbon.lower[20], {26.0f, 30.0f}));

    const Vec2 distant[] = {{0.0f, 0.0f}, {100000.0f, 0.0f}};
    REQUIRE(editor::BuildWireRibbon(distant, {}, loud, Thickness, Range, ribbon));
    CHECK(ribbon.upper.Size() == editor::MaxGraphWireRibbonSteps + 1);
    CHECK(Near(ribbon.upper[editor::MaxGraphWireRibbonSteps].x, 100000.0f));
    const Vec2 tiny[] = {{0.0f, 0.0f}, {1.0f, 0.0f}};
    REQUIRE(editor::BuildWireRibbon(tiny, {}, loud, Thickness, Range, ribbon));
    CHECK(ribbon.upper.Size() == 2);
}

// 그릴 것이 없으면 앞 띠를 비운다.
TEST(GraphView_WireRibbonEmpty) {
    SystemAllocator allocator;
    GraphWireRibbon ribbon(allocator);
    const Vec2 line[] = {{0.0f, 0.0f}, {30.0f, 0.0f}};
    const Vec2 same[] = {{5.0f, 5.0f}, {5.0f, 5.0f}};
    const float loud[] = {1.0f};
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float quiet[] = {0.0f, -1.0f, nan};
    const auto isEmptyAfter = [&](Span<const Vec2> points, Span<const float> history) noexcept {
        const bool filled =
            editor::BuildWireRibbon(line, {}, loud, Thickness, Range, ribbon).IsOk() &&
            !ribbon.upper.IsEmpty();
        return filled &&
               editor::BuildWireRibbon(points, {}, history, Thickness, Range, ribbon).IsOk() &&
               ribbon.peak == 0.0f && ribbon.upper.IsEmpty() && ribbon.lower.IsEmpty() &&
               ribbon.triangles.IsEmpty();
    };
    CHECK(isEmptyAfter(line, {}));
    CHECK(isEmptyAfter(line, quiet));
    CHECK(isEmptyAfter(same, loud));
    CHECK(isEmptyAfter(Span<const Vec2>(line, 1), loud));
    CHECK(isEmptyAfter({}, loud));
    const Vec2 broken[] = {{0.0f, 0.0f}, {nan, 0.0f}};
    CHECK(isEmptyAfter(broken, loud));
}

// 값 연결선은 0이면 흐리고 1이면 평소 색이다. 신호는 색을 바꾸지 않는다.
TEST(GraphView_WireActivityLook) {
    GraphWireLook look;
    look.color = LinearColor{0.8f, 0.4f, 0.2f, 1.0f};
    look.thickness = Thickness;
    const auto colorAt = [&](GraphWireActivityKind kind, float level) noexcept {
        return editor::ApplyWireActivity(look, {.kind = kind, .level = level, .history = {}}).color;
    };
    const LinearColor dim = look.color * editor::GraphDisabledWireColorScale;
    CHECK(Near(colorAt(GraphWireActivityKind::Value, 1.0f), look.color));
    CHECK(Near(colorAt(GraphWireActivityKind::Value, 9.0f), look.color));
    CHECK(Near(colorAt(GraphWireActivityKind::Value, 0.0f), dim));
    CHECK(Near(colorAt(GraphWireActivityKind::Value, platform::PlatformMath::QuietNaN<float>()),
               dim));
    CHECK(Near(colorAt(GraphWireActivityKind::Signal, 0.0f), look.color));
    CHECK(Near(colorAt(GraphWireActivityKind::None, 0.0f), look.color));

    // 가중은 굵기도 바꾼다. 돌지 않는 선은 가중 0보다 가늘다.
    const auto thicknessAt = [&](GraphWireActivityKind kind, float level) noexcept {
        return editor::ApplyWireActivity(look, {.kind = kind, .level = level, .history = {}})
            .thickness;
    };
    CHECK(Near(colorAt(GraphWireActivityKind::Idle, 1.0f), dim));
    CHECK(Near(thicknessAt(GraphWireActivityKind::Idle, 1.0f), editor::GraphIdleWireThickness));
    CHECK(Near(colorAt(GraphWireActivityKind::Weight, 0.0f), dim));
    CHECK(Near(colorAt(GraphWireActivityKind::Weight, 1.0f), look.color));
    CHECK(Near(thicknessAt(GraphWireActivityKind::Weight, 0.0f),
               editor::GraphWeightWireMinThickness));
    CHECK(Near(thicknessAt(GraphWireActivityKind::Weight, 0.5f),
               (editor::GraphWeightWireMinThickness + editor::GraphWeightWireMaxThickness) * 0.5f));
    CHECK(Near(thicknessAt(GraphWireActivityKind::Weight, 9.0f),
               editor::GraphWeightWireMaxThickness));
    CHECK(
        Near(thicknessAt(GraphWireActivityKind::Weight, platform::PlatformMath::QuietNaN<float>()),
             editor::GraphWeightWireMinThickness));
    CHECK(Near(thicknessAt(GraphWireActivityKind::Value, 0.0f), Thickness));
    CHECK(Near(thicknessAt(GraphWireActivityKind::None, 0.0f), Thickness));
}

// 끈 노드에 닿은 선에는 묻지 않고 끈 모양을 지킨다. 끈 노드의 통과 핀에 닿은 선은 켠 선과 같다.
TEST(GraphView_DisabledWireHasNoActivity) {
    CanvasBench bench;
    TestEnv& env = bench.env;
    REQUIRE(bench.AddDisabledGate() && bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphEdge disabled = bench.GateEdge();
    const GraphEdge passing = MakeEdge(SampleAdd, env.pinResult, SampleToggle, env.pinIn);
    const Optional<GraphWireLook> plain = canvas.PaintedWireLook(disabled);
    REQUIRE(plain);
    uint32 askedDisabled = 0;
    canvas.SetWireActivitySource(
        GraphWireActivitySource::CreateLambda([&askedDisabled](const GraphEdge& edge) noexcept {
            askedDisabled += edge.toNode == editor::test::CanvasGateNode ? 1 : 0;
            return GraphWireActivity{
                .kind = GraphWireActivityKind::Weight, .level = 1.0f, .history = {}};
        }));
    REQUIRE(bench.Paint());
    CHECK(askedDisabled == 0);
    REQUIRE(canvas.PaintedWireLook(disabled) && canvas.PaintedWireLook(passing));
    CHECK(Near(canvas.PaintedWireLook(disabled)->color, plain->color));
    CHECK(Near(canvas.PaintedWireLook(disabled)->thickness, plain->thickness));
    CHECK(Near(canvas.PaintedWireLook(passing)->thickness, editor::GraphWeightWireMaxThickness));
}

// 화면 안 연결선에만 세기를 묻고 띠나 색으로 보인다. 떼면 평소 모양이다.
TEST(GraphView_CanvasWireActivity) {
    CanvasBench bench;
    TestEnv& env = bench.env;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const float history[] = {0.25f, 0.75f};
    WireProbe probe;
    probe.edge = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    probe.activity = {.kind = GraphWireActivityKind::Signal, .level = 0.0f, .history = history};
    const GraphEdge other = MakeEdge(SampleAdd, env.pinResult, SampleToggle, env.pinIn);
    const Optional<GraphWireLook> plain = canvas.PaintedWireLook(probe.edge);
    REQUIRE(plain);
    Array<GraphEdge> visible(env.allocator);
    REQUIRE(canvas.CollectVisibleWires(visible));
    CHECK(!visible.IsEmpty() && visible.Size() <= canvas.WireCount());
    canvas.SetWireActivitySource(
        GraphWireActivitySource::CreateLambda([&probe](const GraphEdge& edge) noexcept {
            ++probe.asked;
            const bool same = edge.fromNode == probe.edge.fromNode &&
                              edge.fromPin == probe.edge.fromPin &&
                              edge.toNode == probe.edge.toNode && edge.toPin == probe.edge.toPin;
            return same ? probe.activity : GraphWireActivity{};
        }));
    REQUIRE(bench.Paint());
    CHECK(probe.asked == visible.Size());
    CHECK(canvas.PaintedWireSignal(probe.edge) == 0.75f);
    CHECK(canvas.PaintedWireSignal(other) == 0.0f);

    probe.activity = {.kind = GraphWireActivityKind::Value, .level = 0.0f, .history = {}};
    canvas.RefreshWireActivity();
    REQUIRE(bench.Paint());
    CHECK(canvas.PaintedWireSignal(probe.edge) == 0.0f);
    REQUIRE(canvas.PaintedWireLook(probe.edge));
    CHECK(Near(canvas.PaintedWireLook(probe.edge)->color,
               plain->color * editor::GraphDisabledWireColorScale));

    // 화면 밖 연결선은 묻지 않는다.
    const editor::GraphViewTransform home = canvas.View();
    editor::GraphViewTransform away = home;
    away.viewOffset = Vec2{100000.0f, 100000.0f};
    canvas.SetView(away);
    probe.asked = 0;
    REQUIRE(bench.Paint());
    visible.Clear();
    REQUIRE(canvas.CollectVisibleWires(visible));
    CHECK(probe.asked == 0 && visible.IsEmpty());

    canvas.SetView(home);
    canvas.SetWireActivitySource({});
    REQUIRE(bench.Paint());
    CHECK(probe.asked == 0 && canvas.PaintedWireSignal(probe.edge) == 0.0f);
    REQUIRE(canvas.PaintedWireLook(probe.edge));
    CHECK(Near(canvas.PaintedWireLook(probe.edge)->color, plain->color));
}

} // namespace graph_canvas_activity_tests_file
