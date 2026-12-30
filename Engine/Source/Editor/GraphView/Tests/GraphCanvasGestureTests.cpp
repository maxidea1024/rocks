#include "../Private/GraphGestureRules.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphFit.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>

// 캔버스 선택·몸짓 시험이다(Docs/Design/NodeGraph 11.4절 NG5c — 입력 시뮬레이션): 클릭 규칙(하나만·
// Shift 더하기·Ctrl 반전·빈 곳 비움·문턱 안 흔들림·경로 길이), 노드 drag(격자 맞춤·여럿 같은 차·
// Ctrl로 더하기·undo 하나·Esc 취소·capture 상실 commit·밖에서 취소된 bracket), 가장자리 자동 pan,
// marquee 네 종류·미리보기 그리기 순서·Esc, 키(Ctrl+A·Home·방향키·Delete와 CanDelete), 읽기 전용,
// 동기화(지운 노드·그래프 전환), 리뷰 보강(commit 실패 되돌리기·drag 중 모델·그래프 전환·다른
// 포인터· 놓을 때 수식키·몸짓 중 키·핀 누름·drag 중 자동 pan·marquee capture 상실).

using namespace rocks;

namespace graph_canvas_gesture_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::CommandIssue;
using editor::ComputeGraphEdgePan;
using editor::FitGraphBox;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using editor::GraphEditResult;
using editor::GraphMutatorModel;
using editor::GraphNodeElement;
using editor::GraphViewModel;
using editor::GraphViewModelListener;
using editor::GraphViewRead;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 격자 맞춤이 커서 이동에서 뺄 수 있는 최대 거리다(격자 16의 반).
constexpr float GraphDragSnapSlack = 8;
// 시험 노드 자리다(그래프 좌표 = 패널 좌표 — 보기는 1:1·원점). 격자 16의 배수라 drag 맞춤이
// 예측된다.
constexpr Vec2 PlaceA{96, 96};
constexpr Vec2 PlaceB{416, 96};
constexpr Vec2 PlaceAdd{96, 352};
constexpr Vec2 PlaceReroute{416, 352};
constexpr Vec2 PlaceFixed{96, 480};
// 나머지 노드는 화면 밖에 늘어놓는다.
constexpr Vec2 FarOrigin{3200, 3200};
constexpr float FarSpacing = 400;
// 노드 왼쪽 위에서 잡는 자리다(제목 칸 안).
constexpr Vec2 GrabInset{12, 6};
// 재경유 점의 핀 상자를 피해 누르는 자리다.
constexpr Vec2 RerouteGrabInset{3, 3};
// 노드·연결선이 없는 패널 점이다.
constexpr Vec2 EmptyPoint{700, 560};
// 지울 수 없는 시험 종류의 노드다(CanDelete 없음).
constexpr Guid FixedNode = Id(96);
// 핀 목록이 실패해 모델을 읽기 전용으로 만드는 노드다.
constexpr Guid LateNode = Id(95);
// 두 번째 포인터 id다(누른 포인터가 아니다).
constexpr uint32 OtherPointerId = 1;

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

Vec2 PlaceFor(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return PlaceA;
    }

    if (node == SampleParamB) {
        return PlaceB;
    }

    if (node == SampleAdd) {
        return PlaceAdd;
    }

    if (node == SampleReroute) {
        return PlaceReroute;
    }

    if (node == FixedNode) {
        return PlaceFixed;
    }

    return {FarOrigin.x + FarSpacing * static_cast<float>(index), FarOrigin.y};
}

// 늘 실패하는 동적 핀 함수다.
Result<void> GestureFailingPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 시험 노드를 놓은 캔버스다(1:1 보기, 선택 변경 횟수).
struct GestureBench {
    explicit GestureBench(bool withLate = false) noexcept {
        ok = Setup(withLate);
    }

    bool Setup(bool withLate) noexcept {
        NodeTypeDescriptor fixed;
        fixed.type = bench.env.Intern("Test.Fixed");
        fixed.capabilities = NodeCapabilities::CanDuplicate;
        if (!bench.env.registry.RegisterNodeType(bench.env.domain, fixed, ModuleLease())) {
            return false;
        }

        if (withLate) {
            lateType = bench.env.Intern("Test.Late");
            if (!bench.sample.Main().nodes.TryPushBack(MakeNode(bench.env, LateNode, lateType)) ||
                !bench.sample.layout.graphs[0].nodes.TryPushBack(
                    MakeLayout(bench.env, LateNode, FarOrigin.x, FarOrigin.y + FarSpacing))) {
                return false;
            }
        }

        if (!bench.sample.Main().nodes.TryPushBack(MakeNode(bench.env, FixedNode, fixed.type)) ||
            !bench.sample.layout.graphs[0].nodes.TryPushBack(
                MakeLayout(bench.env, FixedNode, 0, 0))) {
            return false;
        }

        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = PlaceFor(layout.node, index++);
        }

        if (!bench.Make()) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        bench.canvas->SetOnSelectionChanged(
            GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept { ++changes; }));
        return bench.Paint();
    }

    // 모델을 읽기 전용으로 만든다(핀 목록이 실패하는 종류를 늦게 등록 — 고장 mutator).
    bool MakeReadOnly() noexcept {
        NodeTypeDescriptor late;
        late.type = lateType;
        late.dynamicPins = &GestureFailingPins;
        return bench.env.registry.RegisterNodeType(bench.env.domain, late, ModuleLease()) &&
               bench.model->IsReadOnly() && bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 노드 제목 칸 안의 패널 점이다.
    Vec2 Grab(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr ? bench.canvas->View().GraphToPanel(
                                        element->GraphPosition() +
                                        (element->Content().reroute ? RerouteGrabInset : GrabInset))
                                  : Vec2{-1, -1};
    }

    bool Down(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Left);
    }

    // clicks번째 누름과 뗌이다.
    bool RepeatedClick(Vec2 at, uint8 clicks) noexcept {
        ui::PointerEvent event{PointerEventType::Down, at};
        event.button = input::MouseButton::Left;
        event.clickCount = clicks;
        return static_cast<bool>(bench.app.RoutePointer(event)) && Up(at);
    }

    bool Move(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left);
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Click(Vec2 at) noexcept {
        return Down(at) && Up(at);
    }

    // 다른 포인터(id 1)의 왼쪽 버튼 사건이다.
    bool OtherPointer(PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        event.pointerId = OtherPointerId;
        return static_cast<bool>(bench.app.RoutePointer(event));
    }

    // 노드의 첫 입력 핀 위젯 가운데 패널 점이다.
    Vec2 FirstInputPin(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr || element->Layout().inputs.IsEmpty()) {
            return {-1, -1};
        }

        return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                 element->Layout().inputs[0].widget.Center());
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && Move(to) && Up(to);
    }

    // 수식키를 누르거나 뗀다.
    bool Modifier(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    bool Key(input::Key key, bool control = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.control = control;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled();
    }

    // 선택이 nodes와 같은 집합인지다.
    bool SelectionIs(std::initializer_list<Guid> nodes) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        return true;
    }

    // 문서 배치의 노드 위치다(없으면 비었다).
    Optional<Vec2> PositionOf(Guid node) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return {};
        }

        for (const GraphLayout& graph : read.Value().Layout().graphs) {
            if (!(graph.graph == SampleMain)) {
                continue;
            }

            for (const NodeLayout& entry : graph.nodes) {
                if (entry.node == node) {
                    return entry.position;
                }
            }
        }

        return {};
    }

    bool At(Guid node, Vec2 expected) noexcept {
        const Optional<Vec2> position = PositionOf(node);
        return position && Near(*position, expected);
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

    CanvasBench bench;
    Name lateType;
    uint32 changes = 0;
    bool ok = false;
};

} // namespace

TEST(GraphView_CanvasGestureClick) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 수식키 없는 클릭은 그 노드만이다. 선택 노드는 위에 그린다.
    REQUIRE(gesture.Click(gesture.Grab(SampleParamA)));
    CHECK(gesture.SelectionIs({SampleParamA}));
    CHECK(gesture.changes == 1);
    REQUIRE(canvas.NodeElementCount() > 0);
    const GraphNodeElement* top = canvas.PaintedNodeAt(canvas.NodeElementCount() - 1);
    REQUIRE(top != nullptr);
    CHECK(top->Content().node == SampleParamA);
    CHECK(top->Selected());
    CHECK(canvas.HitTestGraph(gesture.Grab(SampleParamA)).node == SampleParamA);

    // Shift는 더하고 Ctrl은 뒤집는다.
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Click(gesture.Grab(SampleParamB)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, true));
    REQUIRE(gesture.Click(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, false));
    CHECK(gesture.SelectionIs({SampleParamB}));
    CHECK(!canvas.FindNodeElement(SampleParamA)->Selected());

    // 빈 곳 클릭은 비운다(같은 선택이면 알리지 않는다).
    REQUIRE(gesture.Click(EmptyPoint));
    CHECK(canvas.Selection().IsEmpty());
    const uint32 changes = gesture.changes;
    REQUIRE(gesture.Click(EmptyPoint));
    CHECK(gesture.changes == changes);

    // 문턱 안 흔들림은 클릭이다(옮기지 않는다).
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{3, 0}));
    CHECK(!canvas.NodeDragOpen());
    REQUIRE(gesture.Up(grab + Vec2{3, 0}));
    CHECK(gesture.SelectionIs({SampleParamA}));
    CHECK(gesture.At(SampleParamA, PlaceA));
    CHECK(!gesture.bench.model->CanUndo());

    // 경로 길이로 잰다: 갔다 돌아온 왕복(변위 0)은 drag라 선택 둘이 그대로다(클릭이면 하나만).
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Click(gesture.Grab(SampleParamB)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{4, 0}));
    REQUIRE(gesture.Move(grab));
    CHECK(canvas.NodeDragOpen());
    REQUIRE(gesture.Up(grab));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));
    CHECK(gesture.At(SampleParamA, PlaceA));
}

// 노드 두 번 누르기: 두 번째 누름에 한 번 부르고 선택과 문서는 그대로다. 핀·빈 곳·세 번째 누름은
// 부르지 않는다.
TEST(GraphView_CanvasGestureNodeDoubleClick) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();
    const Vec2 grab = gesture.Grab(SampleParamA);

    // 처리기가 없으면 여느 클릭이다.
    REQUIRE(gesture.RepeatedClick(grab, 1) && gesture.RepeatedClick(grab, 2));
    CHECK(gesture.SelectionIs({SampleParamA}));

    uint32 calls = 0;
    Guid opened{};
    canvas.SetOnNodeDoubleClicked(
        GraphCanvas::NodeDoubleClickedHandler::CreateLambda([&](Guid node) noexcept {
            ++calls;
            opened = node;
        }));
    REQUIRE(gesture.RepeatedClick(grab, 1));
    CHECK(calls == 0);
    REQUIRE(gesture.RepeatedClick(grab, 2));
    CHECK(calls == 1 && opened == SampleParamA && gesture.SelectionIs({SampleParamA}));
    REQUIRE(gesture.RepeatedClick(grab, 3));
    CHECK(calls == 1);

    // 두 번째 누름에서 끌어도 옮기지 않는다.
    ui::PointerEvent press{PointerEventType::Down, grab};
    press.button = input::MouseButton::Left;
    press.clickCount = 2;
    REQUIRE(gesture.bench.app.RoutePointer(press));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}) && gesture.Up(grab + Vec2{64, 0}));
    CHECK(calls == 2 && gesture.At(SampleParamA, PlaceA) && !gesture.bench.model->CanUndo());

    REQUIRE(gesture.RepeatedClick(gesture.FirstInputPin(SampleAdd), 2));
    REQUIRE(gesture.RepeatedClick(EmptyPoint, 2));
    CHECK(calls == 2);
    canvas.SetOnNodeDoubleClicked({});
    REQUIRE(gesture.RepeatedClick(gesture.Grab(SampleParamB), 2));
    CHECK(calls == 2 && gesture.SelectionIs({SampleParamB}));
}

TEST(GraphView_CanvasGestureNodeDrag) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 선택되지 않은 노드 drag는 그 노드만 선택하고 기준 노드를 격자 16에 맞춘다(466, 126 → 464,
    // 128).
    const Vec2 grab = gesture.Grab(SampleParamB);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{50, 30}));
    CHECK(canvas.NodeDragOpen());
    CHECK(gesture.At(SampleParamB, {464, 128}));
    REQUIRE(gesture.Up(grab + Vec2{50, 30}));
    CHECK(!canvas.NodeDragOpen());
    CHECK(gesture.SelectionIs({SampleParamB}));
    CHECK(gesture.At(SampleParamB, {464, 128}));

    // 한 번의 drag가 undo 하나다.
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    CHECK(gesture.At(SampleParamB, PlaceB));
    CHECK(!gesture.bench.model->CanUndo());
    REQUIRE(gesture.bench.Paint());

    // 여럿 선택 drag는 같은 차다.
    REQUIRE(gesture.Click(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Click(gesture.Grab(SampleParamB)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    REQUIRE(gesture.Drag(gesture.Grab(SampleParamA), gesture.Grab(SampleParamA) + Vec2{32, 64}));
    CHECK(gesture.At(SampleParamA, {128, 160}));
    CHECK(gesture.At(SampleParamB, {448, 160}));

    // Ctrl로 선택되지 않은 노드를 끌면 더해 함께 옮긴다(136, 372 → 144, 368: 차 48, 16).
    REQUIRE(gesture.Click(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, true));
    REQUIRE(gesture.Drag(gesture.Grab(SampleAdd), gesture.Grab(SampleAdd) + Vec2{40, 20}));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleAdd}));
    CHECK(gesture.At(SampleAdd, {144, 368}));
    CHECK(gesture.At(SampleParamA, {176, 176}));
}

TEST(GraphView_CanvasGestureDragCancel) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // Esc는 원래 자리로 되돌리고 undo를 남기지 않는다. 그 뒤 이동은 옮기지 않는다.
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    CHECK(gesture.At(SampleParamA, {160, 96}));
    CHECK(gesture.Key(input::Key::Escape));
    CHECK(!canvas.NodeDragOpen());
    CHECK(gesture.At(SampleParamA, PlaceA));
    REQUIRE(gesture.Move(grab + Vec2{128, 0}));
    CHECK(gesture.At(SampleParamA, PlaceA));
    REQUIRE(gesture.Up(grab + Vec2{128, 0}));
    CHECK(!gesture.bench.model->CanUndo());
    // 몸짓이 없으면 Esc는 처리하지 않는다.
    CHECK(!gesture.Key(input::Key::Escape));

    // capture를 잃으면 commit한다.
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    gesture.bench.app.ReleasePointerCaptures(canvas);
    CHECK(!canvas.NodeDragOpen());
    CHECK(gesture.At(SampleParamA, {160, 96}));
    CHECK(gesture.bench.model->CanUndo());
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    REQUIRE(gesture.bench.Paint());

    // 밖에서 bracket이 취소되면 다음 이동에서 몸짓을 끝낸다(다시 열지 않는다).
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    REQUIRE(gesture.bench.model->CancelInteraction(gesture.bench.canvas.Get()).IsSuccess());
    REQUIRE(gesture.Move(grab + Vec2{96, 0}));
    CHECK(!canvas.NodeDragOpen());
    CHECK(gesture.bench.model->InteractionOwner() == nullptr);
    CHECK(gesture.At(SampleParamA, PlaceA));
    REQUIRE(gesture.Up(grab + Vec2{96, 0}));
    CHECK(!gesture.bench.model->CanUndo());
}

TEST(GraphView_CanvasGestureEdgePan) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();
    const Vec2 start{300, 260};
    const Vec2 edge{CanvasViewport.x - 5, 260};
    const Vec2 pan = ComputeGraphEdgePan(edge, CanvasViewport);
    REQUIRE(pan.x > 0.0f);
    REQUIRE(gesture.Down(start));
    REQUIRE(gesture.Move(edge));
    CHECK(Near(canvas.View().viewOffset, Vec2{pan.x / canvas.View().Zoom(), 0}));
    // 가운데로 돌아오면 더 옮기지 않는다.
    const Vec2 offset = canvas.View().viewOffset;
    REQUIRE(gesture.Move(start));
    CHECK(Near(canvas.View().viewOffset, offset));
    REQUIRE(gesture.Up(start));
}

TEST(GraphView_CanvasGestureMarquee) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 바꾸기: 겹친 노드(A·B). 끄는 동안은 미리보기만 그리고(위에 그림) 선택은 그대로다.
    REQUIRE(gesture.Down({60, 60}));
    CHECK(!canvas.MarqueeBox());
    REQUIRE(gesture.Move({600, 150}));
    REQUIRE(gesture.bench.Paint());
    REQUIRE(canvas.MarqueeBox());
    CHECK(Near(canvas.MarqueeBox()->min, {60, 60}));
    CHECK(Near(canvas.MarqueeBox()->max, {600, 150}));
    CHECK(canvas.Selection().IsEmpty());
    CHECK(canvas.FindNodeElement(SampleParamA)->Selected());
    CHECK(canvas.FindNodeElement(SampleParamB)->Selected());
    const usize count = canvas.NodeElementCount();
    REQUIRE(count >= 2);
    CHECK(canvas.PaintedNodeAt(count - 1)->Selected());
    CHECK(canvas.PaintedNodeAt(count - 2)->Selected());
    CHECK(!canvas.PaintedNodeAt(count - 3)->Selected());
    REQUIRE(gesture.Up({600, 150}));
    CHECK(!canvas.MarqueeBox());
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));

    // Shift 더하기.
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Drag({60, 300}, {600, 400}));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB, SampleAdd, SampleReroute}));

    // Alt는 자르기 선이다(11.4.15절 GD-V128 — 선택은 그대로다). 빼기는 Ctrl로 한다.
    REQUIRE(gesture.Modifier(input::Key::LeftAlt, true));
    REQUIRE(gesture.Down({380, 60}));
    REQUIRE(gesture.Move({600, 150}));
    CHECK(canvas.SliceLine() && !canvas.MarqueeBox());
    REQUIRE(gesture.Up({600, 150}));
    REQUIRE(gesture.Modifier(input::Key::LeftAlt, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB, SampleAdd, SampleReroute}));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, true));
    REQUIRE(gesture.Drag({380, 60}, {600, 150}));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleAdd, SampleReroute}));

    // Ctrl 반전(대칭차).
    REQUIRE(gesture.Modifier(input::Key::LeftControl, true));
    REQUIRE(gesture.Drag({60, 60}, {300, 400}));
    REQUIRE(gesture.Modifier(input::Key::LeftControl, false));
    CHECK(gesture.SelectionIs({SampleReroute}));

    // Esc는 미리보기를 버리고 선택을 그대로 둔다.
    REQUIRE(gesture.Down({60, 60}));
    REQUIRE(gesture.Move({600, 150}));
    CHECK(canvas.FindNodeElement(SampleParamA)->Selected());
    CHECK(gesture.Key(input::Key::Escape));
    CHECK(!canvas.MarqueeBox());
    CHECK(!canvas.FindNodeElement(SampleParamA)->Selected());
    REQUIRE(gesture.Up({600, 150}));
    CHECK(gesture.SelectionIs({SampleReroute}));
}

TEST(GraphView_CanvasGestureKeys) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // Ctrl+A는 지금 그래프 노드 전부다.
    CHECK(gesture.Key(input::Key::A, true));
    CHECK(canvas.Selection().Count() == gesture.bench.sample.Main().nodes.Size());

    // Home: 선택이 있으면 선택 상자, 없으면 전체.
    const Guid onlyA[] = {SampleParamA};
    canvas.SetSelection(onlyA);
    CHECK(gesture.SelectionIs({SampleParamA}));
    const Optional<Box2<float>> bounds = canvas.NodeBounds(SampleParamA);
    REQUIRE(bounds);
    const Optional<GraphViewTransform> fitted =
        FitGraphBox(Span<const Box2<float>>(&*bounds, 1), CanvasViewport);
    REQUIRE(fitted);
    CHECK(gesture.Key(input::Key::Home));
    CHECK(canvas.View() == *fitted);
    canvas.ClearSelection();
    CHECK(gesture.Key(input::Key::Home));
    const GraphViewTransform all = canvas.View();
    REQUIRE(canvas.FitAll());
    CHECK(canvas.View() == all);
    canvas.SetView(GraphViewTransform{});
    REQUIRE(gesture.bench.Paint());

    // 방향키는 선택 노드를 격자 한 칸 옮기는 명령 하나다(선택이 없으면 처리하지 않는다 — 초점
    // 탐색으로 넘어간다, UE와 같다).
    (void)gesture.Key(input::Key::Right);
    CHECK(!gesture.bench.model->CanUndo());
    const Guid pair[] = {SampleParamA, SampleParamB};
    canvas.SetSelection(pair);
    CHECK(gesture.Key(input::Key::Right));
    CHECK(gesture.At(SampleParamA, {112, 96}));
    CHECK(gesture.At(SampleParamB, {432, 96}));
    CHECK(gesture.Key(input::Key::Up));
    CHECK(gesture.At(SampleParamA, {112, 80}));
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    CHECK(gesture.At(SampleParamA, PlaceA));
    CHECK(gesture.At(SampleParamB, PlaceB));
    REQUIRE(gesture.bench.Paint());

    // Delete는 지울 수 있는 노드만 지우고(undo 하나) 지운 노드는 선택에서 빠진다.
    const Guid doomed[] = {SampleParamA, FixedNode};
    canvas.SetSelection(doomed);
    CHECK(gesture.Key(input::Key::Delete));
    CHECK(!gesture.HasNode(SampleParamA));
    CHECK(gesture.HasNode(FixedNode));
    REQUIRE(gesture.bench.Paint());
    CHECK(gesture.SelectionIs({FixedNode}));
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    CHECK(gesture.HasNode(SampleParamA));
    CHECK(!gesture.bench.model->CanUndo());
    // 지울 수 있는 노드가 없으면 빈 성공이다.
    CHECK(canvas.DeleteSelection().IsSuccess());
    CHECK(!gesture.bench.model->CanUndo());
}

TEST(GraphView_CanvasGestureReadOnly) {
    GestureBench gesture(true);
    REQUIRE(gesture.ok);
    REQUIRE(gesture.MakeReadOnly());
    GraphCanvas& canvas = gesture.Canvas();

    // 읽기 전용이면 drag는 선택만 바꾸고 옮기지 않는다. Delete·방향키는 처리하지 않는다.
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    CHECK(!canvas.NodeDragOpen());
    REQUIRE(gesture.Up(grab + Vec2{64, 0}));
    CHECK(gesture.SelectionIs({SampleParamA}));
    CHECK(gesture.At(SampleParamA, PlaceA));
    CHECK(!gesture.Key(input::Key::Delete));
    (void)gesture.Key(input::Key::Right);
    CHECK(gesture.HasNode(SampleParamA));
    CHECK(gesture.At(SampleParamA, PlaceA));
    // marquee는 읽기 전용이어도 된다.
    REQUIRE(gesture.Drag({60, 60}, {600, 150}));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));
}

TEST(GraphView_CanvasGestureSelectionSync) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 화면에 없는 id는 버린다.
    const Guid requested[] = {SampleParamA, SampleParamB, SampleInner};
    canvas.SetSelection(requested);
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));
    CHECK(gesture.changes == 1);

    // 밖에서 지운 노드는 다음 배치에서 빠지고 알린다.
    GraphCommandList list(gesture.bench.env.allocator);
    const Guid removed[] = {SampleParamA};
    REQUIRE(list.RemoveNodes(SampleMain, removed));
    REQUIRE(gesture.bench.model->Execute(list, Text()).IsSuccess());
    REQUIRE(gesture.bench.Paint());
    CHECK(gesture.SelectionIs({SampleParamB}));
    CHECK(gesture.changes == 2);

    // 그래프를 바꾸면 비운다.
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    CHECK(canvas.Selection().IsEmpty());
    CHECK(gesture.changes == 3);
    REQUIRE(gesture.bench.Paint());
    CHECK(gesture.Key(input::Key::A, true));
    CHECK(canvas.Selection().Count() == 3);
}

TEST(GraphView_CanvasGestureCommitRefused) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();
    auto refusing = SharedPtr<editor::test::GraphForwardingModel>::TryMake(
        gesture.bench.env.allocator, gesture.bench.env.allocator, gesture.bench.model);
    REQUIRE(refusing);
    refusing.Value()->refuseCommits = true;
    REQUIRE(refusing.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<GraphViewModel>(refusing.Value())));
    // 모델을 바꾸면 첫 배치에서 다시 맞추므로 1:1 보기로 되돌린다.
    REQUIRE(gesture.bench.Paint());
    canvas.SetView(GraphViewTransform{});
    REQUIRE(gesture.bench.Paint());

    // commit이 거부되면 bracket을 되돌린다(원래 자리, 열린 bracket 없음).
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    CHECK(canvas.NodeDragOpen());
    CHECK(gesture.At(SampleParamA, {160, 96}));
    REQUIRE(gesture.Up(grab + Vec2{64, 0}));
    CHECK(refusing.Value()->commits == 1);
    CHECK(gesture.bench.model->InteractionOwner() == nullptr);
    CHECK(gesture.At(SampleParamA, PlaceA));
    CHECK(!gesture.bench.model->CanUndo());

    // capture 상실도 같다.
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    gesture.bench.app.ReleasePointerCaptures(canvas);
    CHECK(refusing.Value()->commits == 2);
    CHECK(gesture.bench.model->InteractionOwner() == nullptr);
    CHECK(gesture.At(SampleParamA, PlaceA));

    // 캔버스를 다른 모델로 바꾸면 남은 구독이 없다(감싼 모델이 안 모델보다 먼저 부서진다).
    REQUIRE(canvas.SetModel(SharedPtr<GraphViewModel>(gesture.bench.model)));
}

TEST(GraphView_CanvasGestureSwitchDuringDrag) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // drag 중 그래프 전환은 bracket을 취소하고 선택을 비운다.
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    REQUIRE(canvas.NodeDragOpen());
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    CHECK(!canvas.NodeDragOpen());
    CHECK(gesture.bench.model->InteractionOwner() == nullptr);
    CHECK(gesture.At(SampleParamA, PlaceA));
    CHECK(canvas.Selection().IsEmpty());
    REQUIRE(gesture.Up(grab + Vec2{64, 0}));
    CHECK(!gesture.bench.model->CanUndo());
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(gesture.bench.Paint());

    // drag 중 모델 바꾸기(같은 모델 다시 걸기)도 취소한다.
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    REQUIRE(canvas.NodeDragOpen());
    REQUIRE(canvas.SetModel(SharedPtr<GraphViewModel>(gesture.bench.model)));
    CHECK(gesture.bench.model->InteractionOwner() == nullptr);
    CHECK(gesture.At(SampleParamA, PlaceA));
    REQUIRE(gesture.Up(grab + Vec2{64, 0}));
    CHECK(!gesture.bench.model->CanUndo());
}

TEST(GraphView_CanvasGesturePointerRules) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 클릭 규칙은 놓을 때 수식키다(UE ClickedOnNode): 누른 뒤 Shift를 누르고 놓으면 더한다.
    REQUIRE(gesture.Click(gesture.Grab(SampleParamB)));
    REQUIRE(gesture.Down(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Up(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));

    // Shift drag는 선택되지 않은 노드를 더해 함께 옮긴다(drag 시작 이동의 수식키).
    REQUIRE(gesture.Click(gesture.Grab(SampleParamA)));
    REQUIRE(gesture.Down(gesture.Grab(SampleParamB)));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, true));
    REQUIRE(gesture.Move(gesture.Grab(SampleParamB) + Vec2{32, 0}));
    REQUIRE(gesture.Modifier(input::Key::LeftShift, false));
    REQUIRE(gesture.Up(gesture.Grab(SampleParamB)));
    CHECK(gesture.SelectionIs({SampleParamA, SampleParamB}));
    CHECK(gesture.At(SampleParamA, {128, 96}));
    CHECK(gesture.At(SampleParamB, {448, 96}));
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    REQUIRE(gesture.bench.Paint());

    // 다른 포인터의 이동·놓기는 몸짓에 들지 않는다.
    const Vec2 grab = gesture.Grab(SampleParamA);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.OtherPointer(PointerEventType::Move, grab + Vec2{64, 0}));
    CHECK(!canvas.NodeDragOpen());
    REQUIRE(gesture.OtherPointer(PointerEventType::Up, grab + Vec2{64, 0}));
    CHECK(gesture.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    REQUIRE(gesture.Move(grab + Vec2{64, 0}));
    CHECK(canvas.NodeDragOpen());
    REQUIRE(gesture.Up(grab + Vec2{64, 0}));
    CHECK(gesture.At(SampleParamA, {160, 96}));
    REQUIRE(gesture.bench.model->Undo().IsSuccess());
    REQUIRE(gesture.bench.Paint());

    // 핀 누름은 노드 drag·marquee가 아니라 연결 drag다(NG5d1 — 선택 그대로, 빈 곳에 놓으면 처리기가
    // 없어 문서 불변).
    const Vec2 pin = gesture.FirstInputPin(SampleAdd);
    REQUIRE(canvas.HitTestGraph(pin).kind == editor::GraphHitKind::Pin);
    const uint32 changes = gesture.changes;
    REQUIRE(gesture.Down(pin));
    CHECK(gesture.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(canvas.ConnectDragOpen());
    REQUIRE(gesture.Move(pin + Vec2{64, 0}));
    CHECK(!canvas.NodeDragOpen());
    CHECK(!canvas.MarqueeBox());
    REQUIRE(gesture.Up(pin + Vec2{64, 0}));
    CHECK(gesture.changes == changes);
    CHECK(!gesture.bench.model->CanUndo());
}

TEST(GraphView_CanvasGestureDuringGesture) {
    GestureBench gesture;
    REQUIRE(gesture.ok);
    GraphCanvas& canvas = gesture.Canvas();

    // 노드 drag 중 가장자리 자동 pan은 보기를 옮기고 노드도 커서를 따라간다.
    const Vec2 grab = gesture.Grab(SampleParamA);
    const Vec2 edge{CanvasViewport.x - 5, grab.y};
    const Vec2 pan = ComputeGraphEdgePan(edge, CanvasViewport);
    REQUIRE(pan.x > 0.0f);
    REQUIRE(gesture.Down(grab));
    REQUIRE(gesture.Move(edge));
    CHECK(canvas.NodeDragOpen());
    CHECK(Near(canvas.View().viewOffset, Vec2{pan.x / canvas.View().Zoom(), 0}));
    const Optional<Vec2> moved = gesture.PositionOf(SampleParamA);
    REQUIRE(moved);
    CHECK(moved->x > PlaceA.x + (edge.x - grab.x) - GraphDragSnapSlack);

    // 몸짓 중 Delete·방향키·Ctrl+A는 처리하지 않는다.
    CHECK(!gesture.Key(input::Key::Delete));
    CHECK(gesture.HasNode(SampleParamA));
    CHECK(!gesture.Key(input::Key::A, true));
    CHECK(gesture.SelectionIs({SampleParamA}));
    (void)gesture.Key(input::Key::Right);
    CHECK(canvas.NodeDragOpen());
    REQUIRE(gesture.Up(edge));
    CHECK(gesture.bench.model->Undo().IsSuccess());
    CHECK(!gesture.bench.model->CanUndo());
    canvas.SetView(GraphViewTransform{});
    REQUIRE(gesture.bench.Paint());

    // marquee 중 capture를 잃으면 미리보기를 버리고 선택은 그대로다.
    REQUIRE(gesture.Click(gesture.Grab(SampleReroute)));
    REQUIRE(gesture.Down({60, 60}));
    REQUIRE(gesture.Move({600, 150}));
    CHECK(canvas.FindNodeElement(SampleParamA)->Selected());
    gesture.bench.app.ReleasePointerCaptures(canvas);
    CHECK(!canvas.MarqueeBox());
    CHECK(!canvas.FindNodeElement(SampleParamA)->Selected());
    CHECK(gesture.SelectionIs({SampleReroute}));
}

} // namespace graph_canvas_gesture_tests_file
