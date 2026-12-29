#include "GraphLinkedNodeTestBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 테두리 노드의 적중과 몸짓 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V168). 본문은 옮기고
// 테두리는 잇는다.

using namespace rocks;

namespace graph_linked_node_gesture_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphCanvas;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;

namespace {

// 놓은 곳을 알리는 처리기를 달고 부른 횟수를 센다. 처리기가 있어야 빈 곳에 놓을 수 있다.
struct DropCounter {
    explicit DropCounter(GraphCanvas& canvas) noexcept {
        canvas.SetOnConnectionDrop(GraphCanvas::ConnectionDropHandler::CreateLambda(
            [this](Vec2 graphPoint, Span<const GraphPinRef> pins) noexcept {
                (void)graphPoint;
                (void)pins;
                ++drops;
            }));
    }

    uint32 drops = 0;
};

bool AllOpaque(LinkedBench& linked) noexcept {
    const Guid nodes[] = {Entry, StateA, StateB, Lone};
    for (const Guid& node : nodes) {
        const GraphNodeElement* element = linked.Node(node);
        if (element == nullptr || element->NodeDimmed() || element->GetRenderOpacity() != 1.0f) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(GraphView_BorderNodeHits) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const GraphHit body = canvas.HitTestGraph(linked.Body(StateA));
    CHECK(body.kind == GraphHitKind::Node && body.node == StateA);
    const GraphHit border = canvas.HitTestGraph(linked.Border(StateA));
    CHECK(border.kind == GraphHitKind::Pin && border.node == StateA);
    CHECK(border.pin == linked.bench.env.pinOut && border.direction == PinDirection::Output);
    const GraphHit entry = canvas.HitTestGraph(linked.Border(Entry));
    CHECK(entry.kind == GraphHitKind::Pin && entry.direction == PinDirection::Output);

    // 가장 멀리서 보아도 테두리는 핀이다.
    GraphViewTransform far;
    far.zoomLevel = 0;
    canvas.SetView(far);
    REQUIRE(linked.bench.Paint());
    const GraphHit small = canvas.HitTestGraph(linked.Border(StateA));
    CHECK(small.kind == GraphHitKind::Pin && small.node == StateA);
    CHECK(canvas.HitTestGraph(linked.Body(StateA)).kind == GraphHitKind::Node);
}

// 누르기만 하면 고른다. 잇기는 문턱을 넘은 뒤에 시작하므로 글이 번쩍이지 않는다.
TEST(GraphView_BorderPressSelects) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Vec2 border = linked.Border(StateA);
    REQUIRE(linked.Down(border));
    CHECK(!canvas.ConnectDragOpen() && canvas.ConnectFeedbackCount() == 0);
    REQUIRE(linked.Move(border + Vec2{2, 0}));
    CHECK(!canvas.ConnectDragOpen() && canvas.ConnectFeedbackCount() == 0);
    REQUIRE(linked.Up(border + Vec2{2, 0}));
    CHECK(canvas.IsSelected(StateA) && canvas.Selection().Count() == 1);

    // Ctrl과 Shift는 고르기에 더한다. 끌어도 잇지 않는다.
    for (const input::Key key : {input::Key::LeftControl, input::Key::LeftShift}) {
        const Guid first[] = {StateA};
        canvas.SetSelection(first);
        REQUIRE(linked.Key(key, true));
        REQUIRE(linked.Click(linked.Border(StateB)));
        CHECK(canvas.IsSelected(StateA) && canvas.IsSelected(StateB));
        REQUIRE(linked.Down(linked.Border(Lone)));
        REQUIRE(linked.Move(LinkedEmptyPoint));
        CHECK(!canvas.ConnectDragOpen());
        REQUIRE(linked.bench.canvas
                    ->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape),
                              ui::KeyChord{.key = input::Key::Escape})
                    .IsHandled());
        REQUIRE(linked.Up(LinkedEmptyPoint));
        REQUIRE(linked.Key(key, false));
    }

    CHECK(!linked.bench.model->CanUndo());
}

TEST(GraphView_BodyMovesAndBorderConnects) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const usize nodes = linked.NodeCount();
    const usize edges = linked.EdgeCount();

    // 본문을 끌면 옮긴다.
    const Vec2 body = linked.Body(Lone);
    REQUIRE(linked.Down(body) && linked.Move(body + Vec2{0, 64}));
    CHECK(canvas.NodeDragOpen() && !canvas.ConnectDragOpen());
    REQUIRE(linked.Up(body + Vec2{0, 64}));
    const Optional<Vec2> moved = linked.Stored(Lone);
    REQUIRE(moved);
    CHECK((*moved == PlaceLone + Vec2{0, 64}));
    CHECK(linked.EdgeCount() == edges);
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());

    // 테두리를 끌어 다른 상태의 아무 데나 놓으면 사이에 연결 노드가 생긴다.
    REQUIRE(linked.Down(linked.Border(StateA)));
    REQUIRE(linked.Move(linked.Body(Lone)));
    REQUIRE(canvas.ConnectDragOpen());
    // 끄는 동안 출발 노드를 강조하지 않는다.
    CHECK(!canvas.HoveredNode() && !canvas.FindNodeElement(StateA)->Hovered());
    REQUIRE(canvas.ConnectTarget());
    CHECK(canvas.ConnectTarget()->node == Lone);
    CHECK(canvas.ConnectTarget()->direction == PinDirection::Input);
    CHECK(canvas.ConnectFeedbackCount() == 1);
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.NodeCount() == nodes + 1 && linked.EdgeCount() == edges + 2);
    const Optional<Vec2> stays = linked.Stored(StateA);
    REQUIRE(stays);
    CHECK(*stays == PlaceA);
    REQUIRE(linked.bench.model->Undo().IsSuccess());
    CHECK(linked.NodeCount() == nodes && linked.EdgeCount() == edges);
    CHECK(!linked.bench.model->CanUndo());
}

// 이을 핀이 없는 노드 위는 빈 곳이 아니다. 새 노드의 글도 메뉴도 없다.
TEST(GraphView_BorderConnectRefusesEntry) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    DropCounter counter(canvas);
    const usize edges = linked.EdgeCount();

    REQUIRE(linked.Down(linked.Border(StateA)));
    REQUIRE(linked.Move(LinkedEmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(linked.Node(Entry)->NodeDimmed());
    CHECK(linked.Node(Entry)->GetRenderOpacity() == canvas.NodeStyle().dimmedNodeAlpha);
    CHECK(!linked.Node(StateA)->NodeDimmed() && !linked.Node(StateB)->NodeDimmed());
    REQUIRE(linked.Move(linked.Body(Entry)));
    CHECK(!canvas.ConnectTarget() && canvas.ConnectFeedbackCount() == 0);

    // 다시 빈 곳으로 나오면 글이 돌아온다.
    REQUIRE(linked.Move(LinkedEmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    REQUIRE(linked.Move(linked.Body(Entry)) && linked.Up(linked.Body(Entry)));
    CHECK(!canvas.ConnectDragOpen() && !canvas.ActionMenuOpen());
    CHECK(counter.drops == 0 && linked.EdgeCount() == edges);
    CHECK(AllOpaque(linked));

    REQUIRE(linked.Drag(linked.Border(StateA), LinkedEmptyPoint));
    CHECK(counter.drops == 1);
}

TEST(GraphView_BorderConnectOverItself) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    DropCounter counter(canvas);
    REQUIRE(linked.Down(linked.Border(StateA)) && linked.Move(LinkedEmptyPoint));
    REQUIRE(linked.Move(linked.Body(StateA)));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(linked.Up(linked.Body(StateA)));
    CHECK(counter.drops == 0 && !canvas.ConnectDragOpen());
    CHECK(!linked.bench.model->CanUndo());
}

// 도메인이 거부하면 노드가 어두워지고 까닭이 보인다. 놓아도 메뉴가 없다.
TEST(GraphView_BorderConnectDenied) {
    LinkedBench linked;
    REQUIRE(linked.ok);
    linked.bench.env.schema.connect = TestConnect::DenyWithReason;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    DropCounter counter(canvas);
    REQUIRE(linked.Down(linked.Border(StateA)) && linked.Move(linked.Body(Lone)));
    CHECK(linked.Node(Lone)->NodeDimmed() && linked.Node(StateB)->NodeDimmed());
    CHECK(linked.FeedbackSays(TestDenyReasonMessage));
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(counter.drops == 0 && !linked.bench.model->CanUndo());
    CHECK(AllOpaque(linked));

    // Esc로 그만두어도 흐린 것이 남지 않는다.
    REQUIRE(linked.Down(linked.Border(StateA)) && linked.Move(linked.Body(Lone)));
    REQUIRE(canvas
                .SendKey(0, input::InputEvent::KeyDown(input::Key::Escape),
                         ui::KeyChord{.key = input::Key::Escape})
                .IsHandled());
    REQUIRE(linked.bench.Paint());
    CHECK(!canvas.ConnectDragOpen() && AllOpaque(linked));
}

TEST(GraphView_BorderDoubleClickAndMenu) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    uint32 calls = 0;
    Guid opened{};
    linked.Canvas().SetOnNodeDoubleClicked(
        GraphCanvas::NodeDoubleClickedHandler::CreateLambda([&](Guid node) noexcept {
            ++calls;
            opened = node;
        }));
    const Vec2 border = linked.Border(StateB);
    REQUIRE(linked.Click(border) && linked.Click(border, 2));
    CHECK(calls == 1 && opened == StateB);
    REQUIRE(linked.Click(linked.Body(StateA)) && linked.Click(linked.Body(StateA), 2));
    CHECK(calls == 2 && opened == StateA);

    // 오른쪽 버튼은 테두리에서도 노드의 메뉴다.
    REQUIRE(linked.bench.Pointer(ui::PointerEventType::Down, border, input::MouseButton::Right));
    REQUIRE(linked.bench.Pointer(ui::PointerEventType::Up, border, input::MouseButton::Right));
    CHECK(linked.bench.menus == 1);
    CHECK(linked.bench.menuKind == editor::GraphContextMenuKind::Node);
}

// Alt로 테두리를 누르면 나가는 전이를 끊는다. 전이는 두 끝이 있어야 하므로 함께 사라진다.
TEST(GraphView_BorderAltBreaks) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    const usize nodes = linked.NodeCount();
    const usize edges = linked.EdgeCount();
    REQUIRE(linked.Key(input::Key::LeftAlt, true));
    REQUIRE(linked.Click(linked.Border(StateA)));
    REQUIRE(linked.Key(input::Key::LeftAlt, false));
    CHECK(linked.Node(AToB) == nullptr && linked.Node(BToA) != nullptr);
    CHECK(linked.NodeCount() == nodes - 1 && linked.EdgeCount() == edges - 2);
    REQUIRE(linked.bench.model->Undo().IsSuccess());
    CHECK(linked.NodeCount() == nodes && linked.EdgeCount() == edges);
}

// 읽기 전용이면 테두리도 본문이다. 두 번 눌러 들어갈 수 있다.
TEST(GraphView_BorderReadOnly) {
    LinkedBench linked;
    REQUIRE(linked.ok && linked.AddLateNode());
    REQUIRE(linked.Start() && linked.MakeReadOnly());
    GraphCanvas& canvas = linked.Canvas();
    uint32 calls = 0;
    canvas.SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
        [&](Guid node) noexcept { calls += node == StateA ? 1 : 0; }));
    const Vec2 border = linked.Border(StateA);
    REQUIRE(linked.Down(border) && linked.Move(LinkedEmptyPoint));
    CHECK(!canvas.ConnectDragOpen() && !canvas.NodeDragOpen());
    REQUIRE(linked.Up(LinkedEmptyPoint));
    CHECK(canvas.IsSelected(StateA));
    REQUIRE(linked.Click(border) && linked.Click(border, 2));
    CHECK(calls == 1);
}

} // namespace graph_linked_node_gesture_tests_file
