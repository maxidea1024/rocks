#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>

// 캔버스 연결 drag 시험이다(Docs/Design/NodeGraph 11.4절 NG5d1 — 입력 시뮬레이션): 출력 → 입력·입력
// → 출력 연결(Execute 하나·undo 하나), 찬 입력 핀 바꾸기, 종류가 다른 핀 Deny(문서 불변·피드백),
// 흐림 (시작 핀 제외·끝나면 지움), 자기 핀에 놓기, 핀 밖 drop(처리기 인자·처리기 없으면 불변),
// Esc·capture 상실, 읽기 전용, 끄는 동안 시작 노드가 밖에서 지워짐, 자동 pan, 미리보기 선 끝점.

using namespace rocks;

namespace graph_canvas_connect_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphNodePinContent;
using editor::GraphPinRef;
using editor::GraphPreviewWire;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 1:1 보기의 노드 자리다(800 × 600 안 — 서로 겹치지 않는다).
constexpr Vec2 PlaceParamA{64, 64};
constexpr Vec2 PlaceParamB{64, 224};
constexpr Vec2 PlaceAdd{384, 64};
constexpr Vec2 PlaceDefaults{384, 224};
constexpr Vec2 PlaceSequence{64, 400};
constexpr Vec2 PlaceStepA{384, 400};
// 그 밖의 노드는 화면 밖에 둔다.
constexpr Vec2 FarOrigin{3200, 3200};
constexpr float FarSpacing = 400;
// 노드가 없는 패널 점이다.
constexpr Vec2 EmptyPoint{700, 560};
// 핀 목록이 늘 실패하는 늦은 종류의 노드다(읽기 전용 모델 만들기).
constexpr Guid LateNode = Id(95);

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

Vec2 ConnectPlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return PlaceParamA;
    }

    if (node == SampleParamB) {
        return PlaceParamB;
    }

    if (node == SampleAdd) {
        return PlaceAdd;
    }

    if (node == SampleDefaults) {
        return PlaceDefaults;
    }

    if (node == SampleSequence) {
        return PlaceSequence;
    }

    if (node == SampleStepA) {
        return PlaceStepA;
    }

    return {FarOrigin.x + FarSpacing * static_cast<float>(index), FarOrigin.y};
}

Result<void> ConnectFailingPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

struct ConnectBench {
    explicit ConnectBench(bool withLate = false) noexcept {
        ok = Setup(withLate);
    }

    bool Setup(bool withLate) noexcept {
        if (withLate) {
            lateType = bench.env.Intern("Test.ConnectLate");
            if (!bench.sample.Main().nodes.TryPushBack(MakeNode(bench.env, LateNode, lateType)) ||
                !bench.sample.layout.graphs[0].nodes.TryPushBack(
                    MakeLayout(bench.env, LateNode, FarOrigin.x, FarOrigin.y + FarSpacing))) {
                return false;
            }
        }

        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = ConnectPlace(layout.node, index++);
        }

        if (!bench.Make()) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    // 모델을 읽기 전용으로 만든다(늦은 종류의 핀 목록이 실패 — 고장 mutator).
    bool MakeReadOnly() noexcept {
        NodeTypeDescriptor late;
        late.type = lateType;
        late.dynamicPins = &ConnectFailingPins;
        return bench.env.registry.RegisterNodeType(bench.env.domain, late, ModuleLease()) &&
               bench.model->IsReadOnly() && bench.Paint();
    }

    // drop 처리기를 단다(부른 횟수·그래프 점·핀을 기억한다).
    void BindDrop() noexcept {
        bench.canvas->SetOnConnectionDrop(GraphCanvas::ConnectionDropHandler::CreateLambda(
            [this](Vec2 graphPoint, Span<const GraphPinRef> pins) noexcept {
                ++drops;
                dropPoint = graphPoint;
                dropPins.Clear();
                (void)dropPins.TryAppend(pins);
            }));
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // node의 direction 핀 key 위젯 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 Pin(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const Array<GraphNodePinContent>& pins =
            input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                         rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    // 노드 제목 칸 안의 패널 점이다(노드 몸통 — 핀 아님).
    Vec2 Body(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() + Vec2{12, 6})
                   : Vec2{-1, -1};
    }

    bool Down(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Move(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && Move(to) && Up(to);
    }

    bool Escape() noexcept {
        ui::KeyChord chord;
        chord.key = input::Key::Escape;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape), chord)
            .IsHandled();
    }

    // 지금 그래프에 from → to 간선이 있는지다.
    bool HasEdge(Guid fromNode, Name fromPin, Guid toNode, Name toPin) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
            if (edge.fromNode == fromNode && edge.fromPin == fromPin && edge.toNode == toNode &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    usize EdgeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().Document().graphs[0].edges.Size() : 0;
    }

    bool HasNode(Guid node) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphNode& candidate : read.Value().Document().graphs[0].nodes) {
            if (candidate.id == node) {
                return true;
            }
        }

        return false;
    }

    bool FeedbackSays(StringView text) noexcept {
        GraphCanvas& canvas = *bench.canvas;
        for (usize index = 0; index < canvas.ConnectFeedbackCount(); ++index) {
            if (canvas.ConnectFeedbackText(index).SourcePattern() == text) {
                return true;
            }
        }

        return false;
    }

    CanvasBench bench;
    Name lateType;
    uint32 drops = 0;
    Vec2 dropPoint{};
    Array<GraphPinRef> dropPins{bench.env.allocator};
    bool ok = false;
};

} // namespace

TEST(GraphView_CanvasConnectOutputToInput) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();

    // 출력 핀을 누르면 바로 연결 drag다(문턱 없음 — 미리보기 선 하나, 시작 핀 자신은 피드백 없음).
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(from));
    CHECK(canvas.ConnectDragOpen());
    CHECK(connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(canvas.PreviewWireCount() == 1);

    // 빈 입력 핀 위는 "Connect"다. 미리보기 선은 핀 → 커서다.
    REQUIRE(connect.Move(to));
    REQUIRE(canvas.ConnectTarget());
    CHECK(canvas.ConnectTarget()->node == SampleDefaults);
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(connect.FeedbackSays("Connect"));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    REQUIRE(preview);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output});
    REQUIRE(endpoint);
    CHECK(Near(preview->start, *endpoint));
    CHECK(Near(preview->end, to));
    CHECK(connect.EdgeCount() == edges);

    // 놓으면 간선 하나·undo 하나이고 drag 상태가 지워진다.
    REQUIRE(connect.Up(to));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(canvas.ConnectFeedbackCount() == 0);
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(connect.EdgeCount() == edges + 1);
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectInputToOutput) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;

    // 입력 핀에서 끌면 미리보기 선은 커서 → 핀이고 간선은 출력 → 입력이다.
    const Vec2 from = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const Vec2 to = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    REQUIRE(preview);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleDefaults, env.pinA, PinDirection::Input});
    REQUIRE(endpoint);
    CHECK(Near(preview->start, to));
    CHECK(Near(preview->end, *endpoint));
    CHECK(connect.FeedbackSays("Connect"));
    REQUIRE(connect.Up(to));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
}

TEST(GraphView_CanvasConnectReplaceAndDeny) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();

    // 찬 입력 핀은 바꾸기다(이전 간선이 빠진다 — 간선 수 그대로, undo 하나).
    const Vec2 paramB = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(paramB));
    REQUIRE(connect.Move(addA));
    CHECK(connect.FeedbackSays("Replace existing input connections"));
    REQUIRE(connect.Up(addA));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.EdgeCount() == edges);
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));

    // 데이터 → 흐름 핀은 Deny다(피드백 Error 문구, 놓아도 문서 불변).
    const Vec2 stepIn = connect.Pin(SampleStepA, PinDirection::Input, env.pinIn);
    REQUIRE(connect.Down(paramB));
    REQUIRE(connect.Move(stepIn));
    CHECK(connect.FeedbackSays("Pin types are not compatible"));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    REQUIRE(connect.Up(stepIn));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 이미 있는 간선과 같은 방향 핀은 막힘 문구다.
    const Vec2 paramA = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(paramA));
    REQUIRE(connect.Move(addA));
    CHECK(connect.FeedbackSays("Already connected"));
    REQUIRE(connect.Move(paramB));
    CHECK(connect.FeedbackSays("Directions are not compatible"));
    REQUIRE(connect.Up(paramB));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectDimming) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const GraphPinRef start{SampleParamB, env.pinValue, PinDirection::Output};
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};
    const GraphPinRef dataIn{SampleDefaults, env.pinA, PinDirection::Input};
    const GraphPinRef otherOut{SampleParamA, env.pinValue, PinDirection::Output};

    // 끄는 동안 이을 수 없는 핀(흐름 입력·같은 방향 출력)만 흐리고 시작 핀은 흐리지 않는다.
    REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    CHECK(canvas.IsPinDimmed(flowIn));
    CHECK(canvas.IsPinDimmed(otherOut));
    CHECK(!canvas.IsPinDimmed(dataIn));
    CHECK(!canvas.IsPinDimmed(start));

    // 끝나면 지운다.
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(!canvas.IsPinDimmed(flowIn));
    CHECK(!canvas.IsPinDimmed(otherOut));
}

TEST(GraphView_CanvasConnectDrops) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);

    // 자기 핀에 놓기는 아무것도 하지 않는다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Up(from));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 처리기가 없으면 빈 곳 drop은 불변이고 "새 노드" 피드백도 없다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(!canvas.ConnectTarget());
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.drops == 0);
    CHECK(connect.EdgeCount() == edges);

    // 처리기가 있으면 빈 곳·노드 몸통 drop은 처리기다(그래프 점·시작 핀).
    connect.BindDrop();
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(connect.FeedbackSays("Place a new node."));
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.drops == 1);
    CHECK(Near(connect.dropPoint, canvas.View().PanelToGraph(EmptyPoint)));
    REQUIRE(connect.dropPins.Size() == 1);
    CHECK(connect.dropPins[0] == (GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output}));
    CHECK(!canvas.ConnectDragOpen());

    const Vec2 body = connect.Body(SampleAdd);
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(body));
    REQUIRE(connect.Up(body));
    CHECK(connect.drops == 2);
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectCancel) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};

    // Esc는 버린다(놓아도 잇지 않는다 — capture는 뗄 때 놓는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    CHECK(connect.Escape());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(!canvas.IsPinDimmed(flowIn));
    REQUIRE(connect.Up(to));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));

    // capture 상실도 버린다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    connect.bench.app.CancelAllPointers();
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 끄는 동안 시작 노드가 밖에서 지워지면 몸짓이 끝난다(놓아도 잇지 않는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    GraphCommandList remove(connect.bench.env.allocator);
    const Guid doomed[] = {SampleParamB};
    REQUIRE(remove.RemoveNodes(SampleMain, doomed));
    REQUIRE(connect.bench.model->Execute(remove, Text::FromValue("Remove")).IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    REQUIRE(connect.Up(to));
    CHECK(!connect.HasNode(SampleParamB));
    CHECK(!connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
}

// 끄는 동안 모델이 바뀌거나(다시 판정·흐림 유지) 캔버스 모델이 바뀌거나 닫히면(버림) 어떻게
// 되는지다.
TEST(GraphView_CanvasConnectModelChanges) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};

    // 밖에서 대상 입력 핀을 채우면 피드백이 바꾸기로 바뀌고 흐림은 그대로다. 놓으면 바꾼다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    CHECK(connect.FeedbackSays("Connect"));
    GraphCommandList fill(connect.bench.env.allocator);
    REQUIRE(
        fill.Connect(SampleMain, MakeEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA)));
    REQUIRE(connect.bench.model->Execute(fill, Text::FromValue("Fill")).IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(canvas.ConnectDragOpen());
    CHECK(connect.FeedbackSays("Replace existing input connections"));
    CHECK(canvas.IsPinDimmed(flowIn));
    REQUIRE(connect.Up(to));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));
    const usize edges = connect.EdgeCount();

    // 같은 노드의 출력 → 입력은 Deny 문구이고 놓아도 문서 불변이다.
    const Vec2 addResult = connect.Pin(SampleAdd, PinDirection::Output, env.pinResult);
    const Vec2 addB = connect.Pin(SampleAdd, PinDirection::Input, env.pinB);
    REQUIRE(connect.Down(addResult));
    REQUIRE(connect.Move(addB));
    CHECK(connect.FeedbackSays("Both pins are on the same node"));
    REQUIRE(connect.Up(addB));
    CHECK(connect.EdgeCount() == edges);

    // 끄는 동안 같은 모델을 다시 달면 drag를 버린다(놓아도 잇지 않고 capture는 뗄 때 놓는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    REQUIRE(canvas.SetModel(connect.bench.model));
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    REQUIRE(connect.Up(to));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));

    // 모델이 닫히면 drag를 버린다(감싼 모델의 닫힘 통지 — 세션 패키지 닫기 대역).
    auto closing = SharedPtr<editor::test::GraphForwardingModel>::TryMake(
        connect.bench.env.allocator, connect.bench.env.allocator, connect.bench.model);
    REQUIRE(closing);
    REQUIRE(closing.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(closing.Value())));
    canvas.SetView(GraphViewTransform{});
    REQUIRE(connect.bench.Paint());
    REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    REQUIRE(canvas.ConnectDragOpen());
    closing.Value()->Close();
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
}

// 수식키(Ctrl·Shift·Alt)를 누른 채 핀을 누르면 연결 drag가 아니다(NG5d2 몫).
TEST(GraphView_CanvasConnectModifierPress) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const input::Key keys[] = {input::Key::LeftControl, input::Key::LeftShift, input::Key::LeftAlt};
    for (const input::Key key : keys) {
        REQUIRE(static_cast<bool>(connect.bench.app.RouteKey(0, input::InputEvent::KeyDown(key))));
        REQUIRE(connect.Down(from));
        CHECK(!canvas.ConnectDragOpen());
        CHECK(canvas.PreviewWireCount() == 0);
        REQUIRE(connect.Up(from));
        REQUIRE(static_cast<bool>(connect.bench.app.RouteKey(0, input::InputEvent::KeyUp(key))));
    }

    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectReadOnlyAndPan) {
    {
        ConnectBench connect(true);
        REQUIRE(connect.ok);
        REQUIRE(connect.MakeReadOnly());
        const TestEnv& env = connect.bench.env;

        // 읽기 전용은 연결 drag가 없다.
        REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
        CHECK(!connect.Canvas().ConnectDragOpen());
        CHECK(connect.Canvas().PreviewWireCount() == 0);
        REQUIRE(connect.Up(EmptyPoint));
    }

    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;

    // 끄는 동안 가장자리에서 보기가 따라가고 미리보기 선 시작은 핀을 따라간다.
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 edge{CanvasViewport.x - 2, from.y};
    REQUIRE(connect.Down(from));
    const GraphViewTransform before = canvas.View();
    REQUIRE(connect.Move(edge));
    CHECK(!(canvas.View().GraphToPanel({}) == before.GraphToPanel({})));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output});
    REQUIRE(preview);
    REQUIRE(endpoint);
    CHECK(Near(preview->start, *endpoint));
    CHECK(Near(preview->end, edge));
    REQUIRE(connect.Up(edge));
}

} // namespace graph_canvas_connect_tests_file
