#include "GraphCanvasTestBench.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/GraphWireActivity.h>
#include <GraphView/GraphWireLook.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphValidation.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/UiTimer.h>

// 캔버스 연결선 시험이다(Docs/Design/NodeGraph 11.4절 NG5b2): 연결선 표(처음·간선 더하기·빼기),
// 모양(데이터·흐름·통과 핀·비활성·고아·자리 노드), 선분 캐시(pan은 그대로, 끝 노드 이동은 닿은
// 선만, 확대는 다시 나눔), 적중(노드 밖 연결선), hover 강조 집합(핀 — 연결 없으면 없음, 연결선 — 그
// 선만)과 시간 비율(수동 시계 — 연결선은 지연 없이, 핀은 0.75초 뒤), fade 타이머 해제, 화면 밖 선
// 건너뛰기, 노드 지우기·그래프 바꾸기·모델 떼기 동기화.

using namespace rocks;

namespace graph_canvas_wire_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::ApplyWireEmphasis;
using editor::ComputeWireLook;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::GraphWireLook;
using editor::test::CanvasBench;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 비활성 시험 노드(통과 쌍 없는 종류)다.
constexpr Guid GateNode = Id(96);
// 퍼뜨린 표본의 보기다(배율 1, 그래프 (−100, −300)이 패널 왼쪽 위).
constexpr Vec2 SpreadViewOffset{-100.0f, -300.0f};
// 퍼뜨린 표본에서 화면 밖으로 보낸 노드 자리다.
constexpr float FarAway = 5000.0f;
// 기본 hover 약화 비율이다(공통 기본 — GraphDomainVisuals).
constexpr float DefaultDarkFraction = 0.8f;

bool NearColor(LinearColor a, LinearColor b) noexcept {
    return math::Abs(a.r - b.r) <= Tolerance && math::Abs(a.g - b.g) <= Tolerance &&
           math::Abs(a.b - b.b) <= Tolerance && math::Abs(a.a - b.a) <= Tolerance;
}

bool SameLook(const GraphWireLook& a, const GraphWireLook& b) noexcept {
    return NearColor(a.color, b.color) && math::Abs(a.thickness - b.thickness) <= Tolerance;
}

// 퍼뜨린 표본에서 화면 밖 두 노드를 잇는 선이다(그리지 않아 선분도 나누지 않는다).
GraphEdge FarEdge(const TestEnv& env) noexcept {
    return MakeEdge(SampleUnknown, env.pinOther, SampleDefaults, env.pinB);
}

// node 출력 첫 핀 색이다(출력 핀 색 방식 연결선의 기본색).
LinearColor OutputColor(const GraphCanvas& canvas, Guid node) noexcept {
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    return element != nullptr && !element->Content().outputs.IsEmpty()
               ? element->Content().outputs[0].color
               : LinearColor{};
}

// 연결선 시험 배치: 간선을 다섯만 남기고(ParamA.Value 하나에서 셋, 흐름 하나, 화면 밖 두 노드 사이
// 하나) 노드를 퍼뜨린다.
bool SpreadSample(CanvasBench& bench) noexcept {
    TestEnv& env = bench.env;
    Graph& main = bench.sample.Main();
    main.edges.Clear();
    if (!main.edges.TryPushBack(MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA)) ||
        !main.edges.TryPushBack(MakeEdge(SampleParamA, env.pinValue, SampleToggle, env.pinIn)) ||
        !main.edges.TryPushBack(
            MakeEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1)) ||
        !main.edges.TryPushBack(MakeEdge(SampleSequence, env.pinThen, SampleStepA, env.pinIn, 0)) ||
        !main.edges.TryPushBack(FarEdge(env))) {
        return false;
    }

    // 표본의 주석 상자는 연결선 바로 아래에 걸친다. 연결선 시험에서는 뺀다.
    bench.sample.layout.graphs[0].comments.Clear();
    float far = FarAway;
    for (NodeLayout& node : bench.sample.layout.graphs[0].nodes) {
        if (node.node == SampleParamA) {
            node.position = Vec2{0.0f, -50.0f};
        } else if (node.node == SampleAdd) {
            node.position = Vec2{400.0f, -250.0f};
        } else if (node.node == SampleToggle) {
            node.position = Vec2{400.0f, -50.0f};
        } else if (node.node == SampleDynamic) {
            node.position = Vec2{400.0f, 150.0f};
        } else if (node.node == SampleSequence) {
            node.position = Vec2{-80.0f, 200.0f};
        } else if (node.node == SampleStepA) {
            node.position = Vec2{150.0f, 200.0f};
        } else {
            node.position = Vec2{far, FarAway};
            far += 300.0f;
        }
    }

    // 간선을 바꿨으므로 정규 순서(GI5)로 다시 정렬한다.
    return static_cast<bool>(CanonicalizeGraphDocument(bench.sample.document, &bench.sample.layout,
                                                       bench.env.names, bench.env.allocator));
}

// 퍼뜨린 표본을 열고 보기를 정한다.
bool MakeSpread(CanvasBench& bench) noexcept {
    if (!SpreadSample(bench) || !bench.Make()) {
        return false;
    }

    GraphViewTransform view;
    view.viewOffset = SpreadViewOffset;
    view.zoomLevel = GraphDefaultZoomLevel;
    bench.canvas->SetView(view);
    return bench.Paint();
}

// edge 곡선의 가운데 점(패널)이다.
Optional<Vec2> WireMiddle(const GraphCanvas& canvas, const GraphEdge& edge) noexcept {
    const Optional<Vec2> start =
        canvas.PinEndpoint(GraphPinRef{edge.fromNode, edge.fromPin, PinDirection::Output});
    const Optional<Vec2> end =
        canvas.PinEndpoint(GraphPinRef{edge.toNode, edge.toPin, PinDirection::Input});
    if (!start || !end) {
        return {};
    }

    return editor::EvaluateWireCurve(editor::ComputeWireCurve(*start, *end), 0.5f);
}

// node의 direction 첫 핀 위젯 가운데(패널)다.
Optional<Vec2> PinCenter(const GraphCanvas& canvas, Guid node, PinDirection direction) noexcept {
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    if (element == nullptr) {
        return {};
    }

    const auto& rows =
        direction == PinDirection::Input ? element->Layout().inputs : element->Layout().outputs;
    if (rows.IsEmpty()) {
        return {};
    }

    return canvas.View().GraphToPanel(element->GraphPosition() + rows[0].widget.Center());
}

bool Hover(CanvasBench& bench, Vec2 at) noexcept {
    return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left);
}

} // namespace

// 연결선 표와 모양: 데이터 1.5·흐름 2.5, 비활성 노드라도 통과 핀에 닿은 선은 그대로, 통과 쌍이 없는
// 비활성 노드에 닿은 선은 색 ×0.5·두께 0.5, 자리 노드에서 나온 선은 기본 핀 색, 고아 핀은 빨강.
TEST(GraphView_CanvasWireLooks) {
    CanvasBench bench;
    TestEnv& env = bench.env;
    const PinDescriptor gatePins[] = {InputPin(env.pinIn, TestFloatType, "In"),
                                      OutputPin(env.pinOut, TestFloatType, "Out")};
    NodeTypeDescriptor gate;
    gate.type = env.Intern("Test.Gate");
    gate.staticPins = gatePins;
    gate.capabilities = DefaultNodeCapabilities | NodeCapabilities::AllowDisable;
    REQUIRE(env.registry.RegisterNodeType(env.domain, gate, ModuleLease()));
    GraphNode gateNode = MakeNode(env, GateNode, gate.type);
    gateNode.enableState = NodeEnableState::Disabled;
    REQUIRE(bench.sample.Main().nodes.TryPushBack(Move(gateNode)));
    REQUIRE(bench.sample.layout.graphs[0].nodes.TryPushBack(MakeLayout(env, GateNode, 200, 100)));
    const GraphEdge gateEdge = MakeEdge(SampleParamB, env.pinValue, GateNode, env.pinIn);
    REQUIRE(bench.sample.Main().edges.TryPushBack(gateEdge));
    // 모델이 표본 문서를 제자리에서 고치므로 간선 수를 먼저 잡는다.
    const usize edgeCount = bench.sample.Main().edges.Size();
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.WireCount() == edgeCount);

    const GraphEdge data = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    const GraphEdge flow = MakeEdge(SampleSequence, env.pinThen, SampleStepA, env.pinIn);
    const GraphEdge pass = MakeEdge(SampleAdd, env.pinResult, SampleToggle, env.pinIn);
    const GraphEdge placeholder = MakeEdge(SampleUnknown, env.pinOther, SampleDefaults, env.pinB);
    const GraphEdge dynamic = MakeEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1);

    Optional<GraphWireLook> look = canvas.PaintedWireLook(data);
    REQUIRE(look);
    CHECK(SameLook(
        *look, GraphWireLook{OutputColor(canvas, SampleParamA), editor::GraphDataWireThickness}));
    look = canvas.PaintedWireLook(flow);
    REQUIRE(look);
    CHECK(SameLook(
        *look, GraphWireLook{OutputColor(canvas, SampleSequence), editor::GraphFlowWireThickness}));
    look = canvas.PaintedWireLook(pass);
    REQUIRE(look);
    CHECK(SameLook(*look,
                   GraphWireLook{OutputColor(canvas, SampleAdd), editor::GraphDataWireThickness}));
    look = canvas.PaintedWireLook(gateEdge);
    REQUIRE(look);
    CHECK(SameLook(*look,
                   ComputeWireLook(OutputColor(canvas, SampleParamB), PinKind::Data, false, true)));
    CHECK(math::Abs(look->thickness - editor::GraphDisabledWireThickness) <= Tolerance);
    look = canvas.PaintedWireLook(placeholder);
    REQUIRE(look);
    CHECK(SameLook(
        *look, GraphWireLook{OutputColor(canvas, SampleUnknown), editor::GraphDataWireThickness}));

    // 동적 핀 Item_1이 사라지면 그 선은 고아 핀에 닿아 빨강이다(표는 그대로, 다시 만들지 않음).
    Array<uint8> bytes(env.allocator);
    REQUIRE(FillRecord(bytes, TestDynamicStruct, 1, 0));
    GraphCommandList shrink(env.allocator);
    REQUIRE(shrink.SetNodeProperties(SampleMain, SampleDynamic, bytes.View()));
    REQUIRE(bench.model->Execute(shrink, Text::FromValue("Shrink")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 1);
    CHECK(canvas.WireCount() == edgeCount);
    look = canvas.PaintedWireLook(dynamic);
    REQUIRE(look);
    CHECK(NearColor(look->color, editor::GraphErrorColor));

    // 간선 빼기·더하기는 표에서 그 줄만 바꾼다.
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(SampleMain, data));
    REQUIRE(bench.model->Execute(cut, Text::FromValue("Cut")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == edgeCount - 1);
    CHECK(!canvas.PaintedWireLook(data));
    REQUIRE(bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == edgeCount);
    CHECK(canvas.PaintedWireLook(data));
    CHECK(canvas.NodeRebuildCount() == 1);

    // 켜고 끄기는 닿은 선 모양을 다시 정한다.
    GraphCommandList enable(env.allocator);
    REQUIRE(enable.SetEnableState(SampleMain, GateNode, NodeEnableState::Enabled));
    REQUIRE(bench.model->Execute(enable, Text::FromValue("Enable")).IsSuccess());
    REQUIRE(bench.Paint());
    look = canvas.PaintedWireLook(gateEdge);
    REQUIRE(look);
    CHECK(SameLook(
        *look, GraphWireLook{OutputColor(canvas, SampleParamB), editor::GraphDataWireThickness}));
    REQUIRE(bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    look = canvas.PaintedWireLook(gateEdge);
    REQUIRE(look);
    CHECK(math::Abs(look->thickness - editor::GraphDisabledWireThickness) <= Tolerance);
    CHECK(canvas.NodeRebuildCount() == 1);
}

// 연결선 표 동기화: 노드를 지우면 닿은 선과 그 선 hover가 빠지고, 그래프를 바꾸면 그 그래프 선으로,
// 모델을 떼면 표가 빈다.
TEST(GraphView_CanvasWireSync) {
    CanvasBench bench;
    REQUIRE(MakeSpread(bench));
    GraphCanvas& canvas = *bench.canvas;
    TestEnv& env = bench.env;
    const GraphEdge toToggle = MakeEdge(SampleParamA, env.pinValue, SampleToggle, env.pinIn);
    REQUIRE(canvas.WireCount() == 5);

    const Optional<Vec2> middle = WireMiddle(canvas, toToggle);
    REQUIRE(middle);
    REQUIRE(Hover(bench, *middle));
    REQUIRE(canvas.HoveredWire());
    const Guid removed[] = {SampleToggle};
    GraphCommandList remove(env.allocator);
    REQUIRE(remove.RemoveNodes(SampleMain, removed));
    REQUIRE(bench.model->Execute(remove, Text::FromValue("Remove")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == 4);
    CHECK(!canvas.HoveredWire());
    CHECK(!canvas.PaintedWireLook(toToggle));
    CHECK(canvas.NodeRebuildCount() == 1);

    // 접힌 그래프에는 간선이 없다.
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == 0);
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == 4);

    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>()));
    REQUIRE(bench.Paint());
    CHECK(canvas.WireCount() == 0);
    CHECK(canvas.HitTestGraph(*middle).kind == GraphHitKind::None);
}

// 선분 캐시: pan은 다시 나누지 않고, 끝 노드 이동은 닿은 선만, 확대 단계 변경(축소)은 화면 안 선을
// 다시 나눈다.
TEST(GraphView_CanvasWireSegments) {
    CanvasBench bench;
    REQUIRE(MakeSpread(bench));
    GraphCanvas& canvas = *bench.canvas;
    const uint64 first = canvas.WireSegmentBuildCount();
    // 화면 안 선은 한 번씩 나뉘었다(그 뒤 그리기는 캐시를 쓴다). 첫 그리기는 전체 보기라 화면 밖
    // 선도 이미 나뉘었을 수 있다.
    CHECK(canvas.WireCount() == 5);
    CHECK(first >= 4);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == first);

    GraphViewTransform view = canvas.View();
    view.Pan(Vec2{20.0f, 10.0f});
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == first);

    GraphCommandList move(bench.env.allocator);
    REQUIRE(
        move.SetLayout(SampleMain, SampleToggle, MakeLayout(bench.env, SampleToggle, 410, -50)));
    REQUIRE(bench.model->Execute(move, Text::FromValue("Move")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == first + 1);

    // 화면 밖 두 노드 사이 선은 끝이 움직여도 그리지 않아 다시 나누지 않는다.
    const GraphEdge far = FarEdge(bench.env);
    const Optional<GraphWireLook> farBefore = canvas.PaintedWireLook(far);
    GraphCommandList away(bench.env.allocator);
    REQUIRE(away.SetLayout(SampleMain, far.toNode,
                           MakeLayout(bench.env, far.toNode, FarAway * 2, FarAway * 2)));
    REQUIRE(bench.model->Execute(away, Text::FromValue("Away")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == first + 1);
    CHECK(static_cast<bool>(canvas.PaintedWireLook(far)) == static_cast<bool>(farBefore));

    view = canvas.View();
    REQUIRE(view.ZoomAbout(Vec2{400.0f, 300.0f}, -1, false));
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() >= first + 1 + 4);
}

// 연결선 모양(NG5b4 GD-V36): 기본 Curve, Line으로 바꾸면 화면 안 선을 다시 나누고 같은 모양을 다시
// 주면 그대로다. 꺾은선 가운데·핀 쪽 꺾임 위가 적중하고 곡선 가운데는 꺾은선에서 떨어지면 적중하지
// 않는다. 꺾은선은 확대 배율이 바뀌면 다시 나누고 pan은 그대로다.
TEST(GraphView_CanvasWireShape) {
    CanvasBench bench;
    REQUIRE(MakeSpread(bench));
    GraphCanvas& canvas = *bench.canvas;
    TestEnv& env = bench.env;
    CHECK(canvas.WireShape() == editor::GraphWireShape::Curve);
    const uint64 curveBuilds = canvas.WireSegmentBuildCount();

    canvas.SetWireShape(editor::GraphWireShape::Line);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireShape() == editor::GraphWireShape::Line);
    const uint64 lineBuilds = canvas.WireSegmentBuildCount();
    CHECK(lineBuilds >= curveBuilds + 4);
    canvas.SetWireShape(editor::GraphWireShape::Line);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == lineBuilds);

    // 꺾은선 위 점이 적중한다(가운데·노드 밖 시작 쪽 수평 선분).
    const GraphEdge toToggle = MakeEdge(SampleParamA, env.pinValue, SampleToggle, env.pinIn);
    const Optional<Vec2> start =
        canvas.PinEndpoint(GraphPinRef{toToggle.fromNode, toToggle.fromPin, PinDirection::Output});
    const Optional<Vec2> end =
        canvas.PinEndpoint(GraphPinRef{toToggle.toNode, toToggle.toPin, PinDirection::Input});
    REQUIRE(start);
    REQUIRE(end);
    const editor::GraphWireForm form{editor::GraphWireShape::Line, canvas.View().Zoom()};
    const editor::GraphWireCurve line = editor::ComputeWirePath(*start, *end, form);
    CHECK(line.shape == editor::GraphWireShape::Line);
    const Vec2 lineMiddle = editor::EvaluateWireCurve(line, 0.5f);
    const editor::GraphHit hit = canvas.HitTestGraph(lineMiddle);
    REQUIRE(hit.kind == GraphHitKind::Wire);
    CHECK(editor::SameGraphEdgeEnds(hit.edge, toToggle));
    const Vec2 stub = *start + Vec2{editor::GraphWireLineStub * form.zoom * 0.75f, 0.0f};
    CHECK(canvas.HitTestGraph(stub).kind == GraphHitKind::Wire);
    // 적중은 커서에 가까운 끝의 방향을 담는다(NG5d2 GD-V40 — 시작은 출력 끝).
    const editor::GraphHit nearOutput = canvas.HitTestGraph(editor::EvaluateWireCurve(line, 0.4f));
    const editor::GraphHit nearInput = canvas.HitTestGraph(editor::EvaluateWireCurve(line, 0.6f));
    REQUIRE(nearOutput.kind == GraphHitKind::Wire);
    REQUIRE(nearInput.kind == GraphHitKind::Wire);
    CHECK(editor::SameGraphEdgeEnds(nearOutput.edge, toToggle));
    CHECK(editor::SameGraphEdgeEnds(nearInput.edge, toToggle));
    CHECK(nearOutput.direction == PinDirection::Output);
    CHECK(nearInput.direction == PinDirection::Input);

    // pan은 다시 나누지 않고 확대는 꺾은선을 다시 나눈다.
    GraphViewTransform view = canvas.View();
    view.Pan(Vec2{20.0f, 10.0f});
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() == lineBuilds);
    view = canvas.View();
    REQUIRE(view.ZoomAbout(Vec2{400.0f, 300.0f}, -1, false));
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireSegmentBuildCount() >= lineBuilds + 4);

    // 되돌리면 곡선이다.
    canvas.SetWireShape(editor::GraphWireShape::Curve);
    REQUIRE(bench.Paint());
    CHECK(canvas.WireShape() == editor::GraphWireShape::Curve);
    const Optional<Vec2> curveMiddle = WireMiddle(canvas, toToggle);
    REQUIRE(curveMiddle);
    const editor::GraphHit curveHit = canvas.HitTestGraph(*curveMiddle);
    REQUIRE(curveHit.kind == GraphHitKind::Wire);
    CHECK(editor::SameGraphEdgeEnds(curveHit.edge, toToggle));
    // 확대 뒤 끝점이다.
    const Optional<Vec2> curveStart =
        canvas.PinEndpoint(GraphPinRef{toToggle.fromNode, toToggle.fromPin, PinDirection::Output});
    const Optional<Vec2> curveEnd =
        canvas.PinEndpoint(GraphPinRef{toToggle.toNode, toToggle.toPin, PinDirection::Input});
    REQUIRE(curveStart);
    REQUIRE(curveEnd);
    const editor::GraphWireCurve curve = editor::ComputeWireCurve(*curveStart, *curveEnd);
    const editor::GraphHit curveOutput =
        canvas.HitTestGraph(editor::EvaluateWireCurve(curve, 0.4f));
    const editor::GraphHit curveInput = canvas.HitTestGraph(editor::EvaluateWireCurve(curve, 0.6f));
    REQUIRE(curveOutput.kind == GraphHitKind::Wire);
    REQUIRE(curveInput.kind == GraphHitKind::Wire);
    CHECK(curveOutput.direction == PinDirection::Output);
    CHECK(curveInput.direction == PinDirection::Input);
}

// 적중과 hover 강조: 노드 밖 연결선 위면 그 선만 강조하고 같은 출력의 다른 선은 흐린다. 연결된 핀
// 강조는 활동이 정한 두께를 바꾸지 않고, 적중의 폭은 평소 두께로 센다(11.4.24절 GD-V180).
TEST(GraphView_CanvasWireWeightHover) {
    CanvasBench bench;
    for (GraphNode& node : bench.sample.Main().nodes) {
        node.enableState = NodeEnableState::Enabled;
    }

    REQUIRE(MakeSpread(bench));
    GraphCanvas& canvas = *bench.canvas;
    TestEnv& env = bench.env;
    const GraphEdge edge = MakeEdge(SampleParamA, env.pinValue, SampleToggle, env.pinIn);
    canvas.SetWireActivitySource(
        editor::GraphWireActivitySource::CreateLambda([](const GraphEdge&) noexcept {
            return editor::GraphWireActivity{
                .kind = editor::GraphWireActivityKind::Weight, .level = 1.0f, .history = {}};
        }));
    REQUIRE(bench.Paint());
    const Optional<Vec2> middle = WireMiddle(canvas, edge);
    REQUIRE(middle && canvas.PaintedWireLook(edge));
    CHECK(math::Abs(canvas.PaintedWireLook(edge)->thickness -
                    editor::GraphWeightWireMaxThickness) <= Tolerance);
    CHECK(canvas.HitTestGraph(*middle).kind == GraphHitKind::Wire);
    CHECK(canvas.HitTestGraph(*middle + Vec2{0.0f, 4.0f}).kind == GraphHitKind::None);

    REQUIRE(Hover(bench, *middle) && canvas.HoveredWire() && bench.Paint());
    bench.clock.Advance(editor::GraphWireHoverFadePeriod);
    REQUIRE(bench.Paint());
    const GraphWireLook base{OutputColor(canvas, SampleParamA), editor::GraphDataWireThickness};
    const GraphWireLook lit = ApplyWireEmphasis(base, true, DefaultDarkFraction, 1.0f);
    CHECK(SameLook(*canvas.PaintedWireLook(edge),
                   GraphWireLook{lit.color, editor::GraphWeightWireMaxThickness}));
}

// hover는 닿은 선을 강조하고, 연결 없는 핀은 강조하지 않는다. 연결선 hover 비율은 바로, 핀 hover
// 비율은 0.75초 뒤 0.6초 동안 오른다.
TEST(GraphView_CanvasWireHover) {
    CanvasBench bench;
    REQUIRE(MakeSpread(bench));
    GraphCanvas& canvas = *bench.canvas;
    TestEnv& env = bench.env;
    const GraphEdge toAdd = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    const GraphEdge toToggle = MakeEdge(SampleParamA, env.pinValue, SampleToggle, env.pinIn);
    const GraphEdge toDynamic = MakeEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1);
    const GraphEdge flow = MakeEdge(SampleSequence, env.pinThen, SampleStepA, env.pinIn);
    const GraphWireLook dataLook{OutputColor(canvas, SampleParamA), editor::GraphDataWireThickness};

    // 빈 곳은 아무것도 아니다.
    CHECK(canvas.HitTestGraph(Vec2{780.0f, 20.0f}).kind == GraphHitKind::None);

    const Optional<Vec2> middle = WireMiddle(canvas, toToggle);
    REQUIRE(middle);
    const editor::GraphHit hit = canvas.HitTestGraph(*middle);
    REQUIRE(hit.kind == GraphHitKind::Wire);
    CHECK(editor::SameGraphEdgeEnds(hit.edge, toToggle));
    // 선에서 허용 거리(2 + 두께/2) 밖은 적중하지 않는다.
    CHECK(canvas.HitTestGraph(*middle + Vec2{0.0f, 4.0f}).kind == GraphHitKind::None);

    REQUIRE(Hover(bench, *middle));
    REQUIRE(canvas.HoveredWire());
    CHECK(!canvas.HoveredPin());
    REQUIRE(bench.Paint());
    // 연결선 hover는 지연 없이 fade를 시작한다(UE OnSplineHoverStateChanged). 0초는 비율 0이라
    // 원래 모양이고, fade 동안 프레임 타이머가 돈다.
    CHECK(SameLook(*canvas.PaintedWireLook(toToggle), dataLook));
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd), dataLook));
    CHECK(bench.app.SecondsUntilNextTimer() == 0.0);
    bench.clock.Advance(editor::GraphWireHoverFadePeriod * 0.5);
    REQUIRE(bench.Paint());
    const float half = editor::ComputeWireHoverFraction(editor::GraphWireHoverFadeDelay +
                                                        editor::GraphWireHoverFadePeriod * 0.5);
    CHECK(half > 0.0f && half < 1.0f);
    CHECK(SameLook(*canvas.PaintedWireLook(toToggle),
                   ApplyWireEmphasis(dataLook, true, DefaultDarkFraction, half)));
    bench.clock.Advance(editor::GraphWireHoverFadePeriod * 0.5);
    REQUIRE(bench.Paint());
    CHECK(SameLook(*canvas.PaintedWireLook(toToggle),
                   ApplyWireEmphasis(dataLook, true, DefaultDarkFraction, 1.0f)));
    // fade가 끝나면 타이머를 놓아 앱을 깨우지 않는다.
    bench.clock.Advance(editor::GraphWireHoverFadePeriod);
    REQUIRE(bench.Paint());
    CHECK(bench.app.SecondsUntilNextTimer() == ui::NoTimerDeadline);
    CHECK(math::Abs(canvas.PaintedWireLook(toToggle)->thickness -
                    editor::GraphDataWireThickness * editor::GraphWireEmphasisThinScale) <=
          Tolerance);
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd),
                   ApplyWireEmphasis(dataLook, false, DefaultDarkFraction, 1.0f)));
    CHECK(SameLook(*canvas.PaintedWireLook(toDynamic),
                   ApplyWireEmphasis(dataLook, false, DefaultDarkFraction, 1.0f)));

    // 연결된 출력 핀 hover: 닿은 선 셋을 강조하고 흐름 선은 흐린다(대상이 바뀌어 비율은 다시
    // 0부터).
    const Optional<Vec2> pin = PinCenter(canvas, SampleParamA, PinDirection::Output);
    REQUIRE(pin);
    REQUIRE(Hover(bench, *pin));
    REQUIRE(canvas.HoveredPin());
    CHECK(!canvas.HoveredWire());
    REQUIRE(bench.Paint());
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd), dataLook));
    bench.clock.Advance(editor::GraphWireHoverFadeDelay + editor::GraphWireHoverFadePeriod);
    REQUIRE(bench.Paint());
    for (const GraphEdge& edge : {toAdd, toToggle, toDynamic}) {
        CHECK(SameLook(*canvas.PaintedWireLook(edge),
                       ApplyWireEmphasis(dataLook, true, DefaultDarkFraction, 1.0f)));
    }

    const GraphWireLook flowLook{OutputColor(canvas, SampleSequence),
                                 editor::GraphFlowWireThickness};
    CHECK(SameLook(*canvas.PaintedWireLook(flow),
                   ApplyWireEmphasis(flowLook, false, DefaultDarkFraction, 1.0f)));

    // 연결 없는 입력 핀(Add.B) hover는 강조하지 않는다.
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr && add->Layout().inputs.Size() >= 2);
    const Vec2 addB =
        canvas.View().GraphToPanel(add->GraphPosition() + add->Layout().inputs[1].widget.Center());
    REQUIRE(Hover(bench, addB));
    REQUIRE(canvas.HoveredPin());
    REQUIRE(bench.Paint());
    bench.clock.Advance(editor::GraphWireHoverFadeDelay + editor::GraphWireHoverFadePeriod);
    REQUIRE(bench.Paint());
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd), dataLook));
    CHECK(SameLook(*canvas.PaintedWireLook(flow), flowLook));

    // 연결된 입력 핀(Add.A) hover는 그 핀에 닿은 선만 강조한다(같은 출력의 다른 선은 흐림).
    const Vec2 addA =
        canvas.View().GraphToPanel(add->GraphPosition() + add->Layout().inputs[0].widget.Center());
    // 포인터 이벤트가 연 프레임을 다음 그리기가 이어 쓰므로 한 번 그린 뒤 시계를 민다.
    REQUIRE(Hover(bench, addA));
    REQUIRE(canvas.HoveredPin());
    CHECK(canvas.HoveredPin()->direction == PinDirection::Input);
    CHECK(canvas.HoveredPin()->pin == env.pinA);
    REQUIRE(bench.Paint());
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd), dataLook));
    bench.clock.Advance(editor::GraphWireHoverFadeDelay + editor::GraphWireHoverFadePeriod);
    REQUIRE(bench.Paint());
    CHECK(SameLook(*canvas.PaintedWireLook(toAdd),
                   ApplyWireEmphasis(dataLook, true, DefaultDarkFraction, 1.0f)));
    CHECK(SameLook(*canvas.PaintedWireLook(toToggle),
                   ApplyWireEmphasis(dataLook, false, DefaultDarkFraction, 1.0f)));

    // hover 연결선을 빼면 hover도 지운다.
    REQUIRE(Hover(bench, *middle));
    REQUIRE(canvas.HoveredWire());
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(SampleMain, toToggle));
    REQUIRE(bench.model->Execute(cut, Text::FromValue("Cut")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(!canvas.HoveredWire());
    CHECK(canvas.HitTestGraph(*middle).kind == GraphHitKind::None);

    // 캔버스를 떠나면 hover가 없다.
    REQUIRE(Hover(bench, *pin));
    REQUIRE(canvas.HoveredPin());
    canvas.OnMouseLeave(0);
    CHECK(!canvas.HoveredPin() && !canvas.HoveredWire());
}

} // namespace graph_canvas_wire_tests_file
