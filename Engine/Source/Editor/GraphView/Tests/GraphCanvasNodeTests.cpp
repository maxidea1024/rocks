#include "GraphCanvasTestBench.h"

#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphNodeElement.h>
#include <Platform/Fatal.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <TestSupport/Test.h>

// 캔버스 노드 시험이다(Docs/Design/NodeGraph 11.4절 NG5b1): 노드 Element 수, 증분 갱신(이동은 다시
// 놓기만, 간선은 양 끝만 다시 채움, 그래프 전환은 다시 만듦), 측정 상자 전체 보기, 적중(핀 위젯·
// slot 여백·빈 곳·LowDetail), 화면 밖 노드의 끝점·상자, hover 핀, 진단 표지, 지우기·더하기가 섞인
// 명령의 그리기 순서, 핀 목록 실패 노드(Error 로그 한 번·오류 줄).

using namespace rocks;

namespace graph_canvas_node_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 비어 있는 그래프 자리로 옮긴 Add 노드 위치다(다른 표본 노드와 겹치지 않는다).
constexpr Vec2 IsolatedPosition{1000, 1000};

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

// 주 그래프 노드마다 채움 횟수를 적는다.
struct FillSnapshot {
    explicit FillSnapshot(Allocator& allocator) noexcept : revisions(allocator) {
    }

    bool Take(CanvasBench& bench) noexcept {
        revisions.Clear();
        for (const GraphNode& node : bench.sample.Main().nodes) {
            const GraphNodeElement* element = bench.canvas->FindNodeElement(node.id);
            if (element == nullptr || !revisions.Insert(Guid(node.id), element->FillRevision())) {
                return false;
            }
        }

        return true;
    }

    // node의 채움 횟수가 찍은 뒤 얼마나 올랐는지다(없으면 큰 값).
    uint64 Grown(CanvasBench& bench, Guid node) const noexcept {
        const uint64* before = revisions.Find(node);
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (before == nullptr || element == nullptr) {
            return ~uint64(0);
        }

        return element->FillRevision() - *before;
    }

    HashMap<Guid, uint64> revisions;
};

bool MoveNode(CanvasBench& bench, Guid node, Vec2 position) noexcept {
    GraphCommandList list(bench.env.allocator);
    if (!list.SetLayout(SampleMain, node, MakeLayout(bench.env, node, position.x, position.y))) {
        return false;
    }

    return bench.model->Execute(list, Text::FromValue("Move")).IsSuccess() && bench.Paint();
}

// Add를 빈 자리로 옮기고 1:1로 그 노드 가운데를 패널 가운데에 둔다.
bool IsolateAdd(CanvasBench& bench) noexcept {
    if (!MoveNode(bench, SampleAdd, IsolatedPosition)) {
        return false;
    }

    const Optional<Box2<float>> bounds = bench.canvas->NodeBounds(SampleAdd);
    if (!bounds) {
        return false;
    }

    GraphViewTransform view;
    view.SetCenter(bounds->Center(), CanvasViewport);
    bench.canvas->SetView(view);
    return bench.Paint();
}

// 핀 목록 실패 시험의 노드(표본 노드 뒤 id)다.
constexpr Guid LateNode = Id(95);

// 늘 실패하는 동적 핀 함수다.
Result<void> FailingPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 핀 목록 실패 Error 로그 문구다(GraphCanvas::FillNode).
constexpr const char* PinsFailedTemplate = "Graph node {Node} pins could not be computed ({Error})";

// GraphView 로그 기록을 레벨·템플릿으로 센다.
class CanvasLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = math::Min(event.messageTemplate.ByteCount(), TextBytes - 1);
            for (usize index = 0; index < bytes; ++index) {
                templates[count][index] = event.messageTemplate.Data()[index];
            }

            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, StringView text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && StringView(templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙인다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct CanvasLogs {
    CanvasLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    CanvasLogCapture capture;
    LogSystem logs;
};

} // namespace

// 첫 배치에서 주 그래프 노드마다 Element가 하나씩이고 측정 상자는 배치 위치에서 시작한다.
TEST(GraphView_CanvasNodeElements) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.NodeElementCount() == bench.sample.Main().nodes.Size());
    CHECK(canvas.NodeRebuildCount() == 1);
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    CHECK(add->Content().inputs.Size() == 3);
    CHECK(add->FillRevision() == 1);
    const Optional<Box2<float>> bounds = canvas.NodeBounds(SampleAdd);
    REQUIRE(bounds);
    CHECK(Near(bounds->min, {120, -20}));
    CHECK(bounds->Size().x > 0 && bounds->Size().y > 0);
    // 하위 그래프 노드는 지금 그래프가 아니라 없다.
    CHECK(canvas.FindNodeElement(SampleInner) == nullptr);
}

// 증분 갱신: 위치만 바꾸면 다시 채우지 않고 다시 놓는다. 간선을 더하면 양 끝만 다시 채운다. 그래프
// 전환은 전부 다시 만든다.
TEST(GraphView_CanvasNodeIncremental) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    FillSnapshot snapshot(bench.env.allocator);
    REQUIRE(snapshot.Take(bench));

    REQUIRE(MoveNode(bench, SampleAdd, {500, 300}));
    const Optional<Box2<float>> moved = canvas.NodeBounds(SampleAdd);
    REQUIRE(moved);
    CHECK(Near(moved->min, {500, 300}));
    for (const GraphNode& node : bench.sample.Main().nodes) {
        CHECK(snapshot.Grown(bench, node.id) == 0);
    }

    GraphCommandList list(bench.env.allocator);
    REQUIRE(list.Connect(
        SampleMain, MakeEdge(SampleParamB, bench.env.pinValue, SampleDefaults, bench.env.pinA)));
    REQUIRE(bench.model->Execute(list, Text::FromValue("Connect")).IsSuccess());
    REQUIRE(bench.Paint());
    for (const GraphNode& node : bench.sample.Main().nodes) {
        const bool end = node.id == SampleParamB || node.id == SampleDefaults;
        CHECK(snapshot.Grown(bench, node.id) == (end ? 1u : 0u));
    }

    const GraphNodeElement* defaults = canvas.FindNodeElement(SampleDefaults);
    REQUIRE(defaults != nullptr);
    REQUIRE(!defaults->Content().inputs.IsEmpty());
    CHECK(defaults->Content().inputs[0].key == bench.env.pinA);
    CHECK(defaults->Content().inputs[0].connected);
    CHECK(canvas.NodeRebuildCount() == 1);

    // undo로 간선이 빠지면 다시 연결 없음이다.
    REQUIRE(bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(!canvas.FindNodeElement(SampleDefaults)->Content().inputs[0].connected);
    CHECK(canvas.NodeRebuildCount() == 1);

    REQUIRE(canvas.SetGraph(SampleCollapsed));
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 2);
    CHECK(canvas.FindNodeElement(SampleAdd) == nullptr);
    CHECK(canvas.FindNodeElement(SampleInner) != nullptr);
}

// 적중: 핀 위젯 상자는 핀, slot 여백은 노드, 노드 밖은 없음, LowDetail에서는 핀 대신 노드다. hover
// 핀은 capture 없는 이동으로 기억한다.
TEST(GraphView_CanvasNodeHit) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    REQUIRE(IsolateAdd(bench));
    GraphCanvas& canvas = *bench.canvas;
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    REQUIRE(!add->Layout().inputs.IsEmpty());
    const GraphViewTransform& view = canvas.View();
    const Vec2 widget =
        view.GraphToPanel(IsolatedPosition + add->Layout().inputs[0].widget.Center());

    const GraphHit pin = canvas.HitTestGraph(widget);
    CHECK(pin.kind == GraphHitKind::Pin);
    CHECK(pin.node == SampleAdd);
    CHECK(pin.pin == bench.env.pinA);
    CHECK(pin.direction == PinDirection::Input);

    // slot 왼쪽 여백(x 0–10)은 노드다.
    const Vec2 margin =
        view.GraphToPanel(IsolatedPosition + Vec2{5, add->Layout().inputs[0].widget.Center().y});
    const GraphHit node = canvas.HitTestGraph(margin);
    CHECK(node.kind == GraphHitKind::Node && node.node == SampleAdd);
    CHECK(canvas.HitTestGraph(view.GraphToPanel(IsolatedPosition - Vec2{40, 40})).kind ==
          GraphHitKind::None);

    // hover 핀.
    REQUIRE(bench.Pointer(PointerEventType::Move, widget, input::MouseButton::Left));
    REQUIRE(canvas.HoveredPin());
    CHECK(*canvas.HoveredPin() == (GraphPinRef{SampleAdd, bench.env.pinA, PinDirection::Input}));
    REQUIRE(bench.Pointer(PointerEventType::Move, margin, input::MouseButton::Left));
    CHECK(!canvas.HoveredPin());

    // 끝점은 입력 x = 14, 줄 세로 중앙이다.
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleAdd, bench.env.pinA, PinDirection::Input});
    REQUIRE(endpoint);
    CHECK(Near(*endpoint, view.GraphToPanel(IsolatedPosition +
                                            Vec2{14, add->Layout().inputs[0].widget.Center().y})));

    // LowDetail(−6)은 핀 적중을 끈다.
    GraphViewTransform low = view;
    low.zoomLevel = 6;
    canvas.SetView(low);
    REQUIRE(bench.Paint());
    const Vec2 lowWidget =
        low.GraphToPanel(IsolatedPosition + add->Layout().inputs[0].widget.Center());
    CHECK(canvas.HitTestGraph(lowWidget).kind == GraphHitKind::Node);
}

// 화면 밖 노드도 측정 상자와 끝점이 있고, 전체 보기는 측정 상자를 쓴다.
TEST(GraphView_CanvasNodeOffscreen) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphViewTransform far;
    far.SetCenter({-5000, -5000}, CanvasViewport);
    canvas.SetView(far);
    REQUIRE(bench.Paint());
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleParamA, bench.env.pinValue, PinDirection::Output});
    REQUIRE(endpoint);
    CHECK(endpoint->x > CanvasViewport.x);
    REQUIRE(canvas.NodeBounds(SampleParamA));

    // 전체 보기의 상자 합에 노드 오른쪽 끝(측정 폭)이 들어간다.
    REQUIRE(canvas.FitAll());
    REQUIRE(bench.Paint());
    const Optional<Box2<float>> last = canvas.NodeBounds(SampleCollapsedNode);
    REQUIRE(last);
    const Vec2 right = canvas.View().GraphToPanel(last->max);
    CHECK(right.x <= CanvasViewport.x && right.y <= CanvasViewport.y);
    CHECK(right.x > 0 && right.y > 0);
}

// 진단 표지: 노드마다 가장 높은 심각도(오류가 경고보다 앞), Info·노드 없는 진단은 버린다. 표지가
// 있으면 오류 줄이 생긴다.
TEST(GraphView_CanvasNodeDiagnostics) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    Allocator& allocator = bench.env.allocator;
    auto make = [&](Guid node, GraphDiagnosticSeverity severity,
                    StringView message) noexcept -> GraphDiagnostic {
        GraphDiagnostic diagnostic(allocator);
        diagnostic.graph = SampleMain;
        diagnostic.node = node;
        diagnostic.severity = severity;
        (void)diagnostic.message.TryAssign(message);
        return diagnostic;
    };

    Array<GraphDiagnostic> diagnostics(allocator);
    REQUIRE(diagnostics.TryPushBack(make(SampleAdd, GraphDiagnosticSeverity::Warning, "Slow")));
    REQUIRE(diagnostics.TryPushBack(make(SampleAdd, GraphDiagnosticSeverity::Error, "Broken")));
    REQUIRE(diagnostics.TryPushBack(make(SampleParamA, GraphDiagnosticSeverity::Warning, "Odd")));
    REQUIRE(diagnostics.TryPushBack(make(SampleParamB, GraphDiagnosticSeverity::Info, "Fine")));
    REQUIRE(diagnostics.TryPushBack(make(Guid{}, GraphDiagnosticSeverity::Error, "Graph")));
    REQUIRE(canvas.SetDiagnostics(diagnostics.View()));
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 2);

    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    const GraphNodeElement* paramA = canvas.FindNodeElement(SampleParamA);
    const GraphNodeElement* paramB = canvas.FindNodeElement(SampleParamB);
    REQUIRE(add != nullptr && paramA != nullptr && paramB != nullptr);
    CHECK(add->Content().marked);
    CHECK(add->Content().markSeverity == GraphDiagnosticSeverity::Error);
    CHECK(add->Layout().hasError);
    CHECK(paramA->Content().markSeverity == GraphDiagnosticSeverity::Warning);
    CHECK(!paramB->Content().marked && !paramB->Layout().hasError);
}

// 한 명령에서 노드를 지우고 더해도 그리기 순서는 그래프 노드 순서(id 순)다.
TEST(GraphView_CanvasNodeOrderAfterMixedEdit) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphCommandList first(bench.env.allocator);
    REQUIRE(first.AddNode(SampleMain, MakeNode(bench.env, Id(50), bench.env.typeAdd),
                          MakeLayout(bench.env, Id(50), 0, 300)));
    REQUIRE(first.AddNode(SampleMain, MakeNode(bench.env, Id(60), bench.env.typeAdd),
                          MakeLayout(bench.env, Id(60), 0, 400)));
    REQUIRE(bench.model->Execute(first, Text::FromValue("Add")).IsSuccess());
    REQUIRE(bench.Paint());

    GraphCommandList mixed(bench.env.allocator);
    const Guid removed[] = {SampleParamA};
    REQUIRE(mixed.RemoveNodes(SampleMain, Span<const Guid>(removed)));
    REQUIRE(mixed.AddNode(SampleMain, MakeNode(bench.env, Id(55), bench.env.typeAdd),
                          MakeLayout(bench.env, Id(55), 0, 350)));
    REQUIRE(bench.model->Execute(mixed, Text::FromValue("Mixed")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 1);

    auto read = bench.model->Read();
    REQUIRE(read);
    const Graph* main = nullptr;
    for (const Graph& graph : read.Value().Document().graphs) {
        if (graph.id == SampleMain) {
            main = &graph;
        }
    }

    REQUIRE(main != nullptr);
    REQUIRE(canvas.NodeElementCount() == main->nodes.Size());
    for (usize index = 0; index < main->nodes.Size(); ++index) {
        const GraphNodeElement* element = canvas.NodeElementAt(index);
        REQUIRE(element != nullptr);
        CHECK(element->Content().node == main->nodes[index].id);
    }

    CHECK(canvas.FindNodeElement(SampleParamA) == nullptr);
    // ParamA가 빠져 ParamB.Value → Reroute만 남는다(Add.A의 연결은 사라짐).
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr && !add->Content().inputs.IsEmpty());
    CHECK(!add->Content().inputs[0].connected);
}

// 핀 목록을 계산하지 못한 노드는 오류 줄이 있고 Error 로그는 노드마다 한 번이다(다시 만들어도).
// mutator는 핀 목록 실패(GI13)가 되는 종류 등록을 통지 없이 거부해 읽기 전용이 되지만 읽기는
// 되므로, 자리 노드로 연 뒤 늘 실패하는 종류를 등록하고 표시 방식을 바꿔 다시 만든다.
TEST(GraphView_CanvasNodePinsFailed) {
    CanvasLogs logs;
    LogInstallScope installed(logs.logs);
    CanvasBench bench;
    const Name lateType = bench.env.Intern("Test.Late");
    REQUIRE(bench.sample.Main().nodes.TryPushBack(MakeNode(bench.env, LateNode, lateType)));
    REQUIRE(
        bench.sample.layout.graphs[0].nodes.TryPushBack(MakeLayout(bench.env, LateNode, 0, 600)));
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    REQUIRE(canvas.FindNodeElement(LateNode) != nullptr);
    CHECK(canvas.FindNodeElement(LateNode)->Content().issue == editor::GraphNodeIssue::UnknownType);

    NodeTypeDescriptor late;
    late.type = lateType;
    late.dynamicPins = &FailingPins;
    REQUIRE(bench.env.registry.RegisterNodeType(bench.env.domain, late, ModuleLease()));
    CHECK(bench.model->IsReadOnly());
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 1);

    canvas.SetPinVisibility(editor::GraphPinVisibility::HideNoConnection);
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 2);
    const GraphNodeElement* failed = canvas.FindNodeElement(LateNode);
    REQUIRE(failed != nullptr);
    CHECK(failed->Content().issue == editor::GraphNodeIssue::PinsFailed);
    CHECK(failed->Content().pinsError == ErrorCode::Unsupported);
    CHECK(failed->Layout().hasError);
    CHECK(logs.Count(LogLevel::Error, PinsFailedTemplate) == 1);

    canvas.SetPinVisibility(editor::GraphPinVisibility::All);
    REQUIRE(bench.Paint());
    CHECK(canvas.NodeRebuildCount() == 3);
    REQUIRE(canvas.FindNodeElement(LateNode) != nullptr);
    CHECK(canvas.FindNodeElement(LateNode)->Layout().hasError);
    CHECK(logs.Count(LogLevel::Error, PinsFailedTemplate) == 1);
}

} // namespace graph_canvas_node_tests_file
