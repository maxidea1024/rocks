#include "GraphLinkedNodeTestBench.h"
#include "../Private/GraphArrowLayer.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 화살표의 끝을 끌어 다시 잇는 몸짓의 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V173). 옮길 수
// 있는지의 규칙은 NodeGraphTools의 GraphRelink 시험에 있다.

using namespace rocks;

namespace graph_relink_gesture_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphArrowEnd;
using editor::GraphArrowEntry;
using editor::GraphCanvas;
using editor::GraphHit;
using editor::GraphHitKind;

namespace {

inline constexpr Guid SecondLink = Id(220);
inline constexpr StringView MoveOne = "Move connection";
inline constexpr StringView MoveMany = "Move {Count} connections";
inline constexpr StringView Mismatch = "This connection cannot go there";
inline constexpr StringView BreaksOther = "Would break another connection";

struct RelinkBench : LinkedBench {
    // 화살표의 끝에 있는 패널 점이다(없으면 (-1, -1)).
    Vec2 End(Guid from, Guid to, bool linked, bool head) noexcept {
        const GraphArrowEntry* arrow = Canvas().ArrowLayer()->FindArrow(from, to, linked);
        return arrow != nullptr && arrow->placed
                   ? Canvas().View().GraphToPanel(head ? arrow->shape.tip : arrow->shape.start)
                   : Vec2{-1, -1};
    }

    bool HasEdge(Guid from, Guid to) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
            if (edge.fromNode == from && edge.toNode == to) {
                return true;
            }
        }

        return false;
    }

    bool Escape() noexcept {
        return Canvas()
                   .SendKey(0, input::InputEvent::KeyDown(input::Key::Escape),
                            ui::KeyChord{.key = input::Key::Escape})
                   .IsHandled() &&
               bench.Paint();
    }

    // 끌던 것이 화면에 남지 않았는가다.
    bool IsClean() noexcept {
        return !Canvas().IsRelinking() && Canvas().ConnectFeedbackCount() == 0 &&
               Canvas().ArrowLayer()->Previews().IsEmpty();
    }

    bool Untouched() noexcept {
        return HasEdge(StateA, AToB) && HasEdge(AToB, StateB) && HasEdge(StateB, BToA) &&
               HasEdge(BToA, StateA) && HasEdge(Entry, StateA) && !bench.model->CanUndo();
    }
};

} // namespace

TEST(GraphView_ArrowEndsAreHandles) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Vec2 head = linked.End(StateA, StateB, true, true);
    const Vec2 tail = linked.End(StateA, StateB, true, false);
    const GraphHit onHead = canvas.HitTestGraph(head);
    CHECK((onHead.kind == GraphHitKind::ArrowEnd &&
           onHead.arrow == GraphArrowEnd{StateA, StateB, true, true}));
    const GraphHit onTail = canvas.HitTestGraph(tail);
    CHECK((onTail.kind == GraphHitKind::ArrowEnd &&
           onTail.arrow == GraphArrowEnd{StateA, StateB, true, false}));
    // 메뉴와 놓기는 화살표의 끝을 모른다.
    CHECK(canvas.HitTestItems(head).kind != GraphHitKind::ArrowEnd);
    // 잡는 거리는 배율을 따른다. 노드가 먼저다.
    CHECK(canvas.HitTestGraph(linked.Body(StateB)).kind == GraphHitKind::Node);
    CHECK(canvas.HitTestGraph(linked.Body(AToB)).kind == GraphHitKind::Node);

    REQUIRE(linked.Move(head));
    const Optional<GraphArrowEnd>& handle = canvas.ArrowLayer()->Handle();
    CHECK((handle && *handle == GraphArrowEnd{StateA, StateB, true, true}));
    REQUIRE(linked.Move(LinkedEmptyPoint));
    CHECK(!canvas.ArrowLayer()->Handle());

    // 겹치면 가까운 것이다.
    const Vec2 other = linked.End(StateB, StateA, true, false);
    const GraphHit closest = canvas.HitTestGraph(head + (head - other).NormalizedOr(Vec2{0, -1}));
    CHECK(closest.kind != GraphHitKind::ArrowEnd || closest.arrow.from == StateA);
}

TEST(GraphView_RelinkMovesTheHead) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const usize nodes = linked.NodeCount();
    const usize edges = linked.EdgeCount();
    REQUIRE(linked.Down(linked.End(StateA, StateB, true, true)));
    CHECK(canvas.IsRelinking() && canvas.ConnectFeedbackCount() == 0);
    CHECK(canvas.Selection().Count() == 0);
    REQUIRE(linked.Move(LinkedEmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    CHECK(canvas.ArrowLayer()->Previews().Size() == 1);
    REQUIRE(linked.Move(linked.Body(Lone)));
    CHECK(linked.FeedbackSays(MoveOne));
    // 놓기 전에는 바뀌지 않는다.
    CHECK(linked.Untouched());
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.IsClean());
    CHECK(linked.HasEdge(StateA, AToB) && linked.HasEdge(AToB, Lone));
    CHECK(!linked.HasEdge(AToB, StateB));
    CHECK(linked.NodeCount() == nodes && linked.EdgeCount() == edges);
    CHECK(canvas.ArrowLayer()->FindArrow(StateA, Lone, true) != nullptr);
    CHECK(canvas.ArrowLayer()->FindArrow(StateA, StateB, true) == nullptr);

    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(linked.Untouched());
    REQUIRE(linked.bench.model->Redo().IsSuccess() && linked.bench.Paint());
    CHECK(linked.HasEdge(AToB, Lone) && linked.NodeCount() == nodes);
}

TEST(GraphView_RelinkMovesTheTail) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    // 테두리에 놓아도 본문과 같다.
    REQUIRE(linked.Drag(linked.End(StateA, StateB, true, false), linked.Border(Lone)));
    CHECK(linked.IsClean());
    CHECK(linked.HasEdge(Lone, AToB) && linked.HasEdge(AToB, StateB));
    CHECK(!linked.HasEdge(StateA, AToB));
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(linked.Untouched());
}

// 고른 연결 노드가 있으면 그것만, 없으면 모두 옮긴다.
TEST(GraphView_RelinkMovesTheSelectedLinks) {
    RelinkBench linked;
    REQUIRE(linked.AddNode(SecondLink, linked.link, PlaceStale));
    REQUIRE(linked.AddEdge(StateA, SecondLink) && linked.AddEdge(SecondLink, StateB));
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(linked.Down(linked.End(StateA, StateB, true, true)));
    REQUIRE(linked.Move(linked.Body(Lone)));
    CHECK(linked.FeedbackSays(MoveMany));
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.HasEdge(AToB, Lone) && linked.HasEdge(SecondLink, Lone));
    // 실행 취소 하나다.
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(linked.HasEdge(SecondLink, StateB) && linked.Untouched());

    const Guid chosen[] = {SecondLink};
    canvas.SetSelection(chosen);
    REQUIRE(linked.bench.Paint());
    REQUIRE(linked.Down(linked.End(StateA, StateB, true, true)));
    REQUIRE(linked.Move(linked.Body(Lone)));
    CHECK(linked.FeedbackSays(MoveOne));
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.HasEdge(AToB, StateB) && linked.HasEdge(SecondLink, Lone));
    CHECK(canvas.IsSelected(SecondLink) && canvas.Selection().Count() == 1);
}

TEST(GraphView_RelinkGivesUp) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Vec2 head = linked.End(StateA, StateB, true, true);
    // 누르기만 했다.
    REQUIRE(linked.Click(head));
    CHECK(linked.IsClean() && linked.Untouched());
    // 빈 곳, 처음의 노드, 입력이 없는 입구다. 메뉴도 뜨지 않는다.
    for (const Vec2 at : {LinkedEmptyPoint, linked.Body(StateB), linked.Body(Entry)}) {
        REQUIRE(linked.Down(head) && linked.Move(at));
        CHECK(canvas.IsRelinking() && canvas.ConnectFeedbackCount() == 0);
        REQUIRE(linked.Up(at));
        CHECK(linked.IsClean() && linked.Untouched());
    }

    // Esc 뒤에 놓아도 옮기지 않는다.
    REQUIRE(linked.Down(head) && linked.Move(linked.Body(Lone)));
    REQUIRE(linked.Escape());
    CHECK(linked.IsClean());
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.Untouched());

    // 판정이 거부한다. 까닭은 이을 때와 같은 글이다.
    linked.bench.env.schema.connect = TestConnect::DenyWithReason;
    REQUIRE(linked.Down(head) && linked.Move(linked.Body(Lone)));
    CHECK(linked.FeedbackSays(TestDenyReasonMessage));
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.IsClean() && linked.Untouched());
}

// 끄는 동안 문서가 바뀌면 멈춘다.
TEST(GraphView_RelinkEndsWhenTheGraphChanges) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    REQUIRE(linked.Drag(linked.End(StateA, StateB, true, true), linked.Body(Lone)));
    REQUIRE(linked.HasEdge(AToB, Lone));
    REQUIRE(linked.Down(linked.End(StateB, StateA, true, true)));
    REQUIRE(linked.Move(linked.Body(Lone)));
    REQUIRE(linked.Canvas().IsRelinking());
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(linked.IsClean());
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.Untouched());
    // 다음 몸짓은 된다.
    REQUIRE(linked.Drag(linked.End(StateB, StateA, true, true), linked.Body(Lone)));
    CHECK(linked.HasEdge(BToA, Lone));
}

// 연결 노드가 없는 화살표는 사이에 아무것도 넣지 않는 판정이어야 한다.
TEST(GraphView_RelinkPlainArrows) {
    RelinkBench linked;
    REQUIRE(linked.Start());
    const Vec2 head = linked.End(Entry, StateA, false, true);
    REQUIRE(linked.Down(head) && linked.Move(linked.Body(Lone)));
    CHECK(linked.FeedbackSays(Mismatch));
    REQUIRE(linked.Up(linked.Body(Lone)));
    CHECK(linked.IsClean() && linked.Untouched());

    // 다른 간선이 끊긴다(StateB로 들어오는 AToB의 간선).
    linked.bench.env.schema.connect = TestConnect::ReplaceBoth;
    REQUIRE(linked.Down(head) && linked.Move(linked.Body(StateB)));
    CHECK(linked.FeedbackSays(BreaksOther));
    REQUIRE(linked.Up(linked.Body(StateB)));
    CHECK(linked.IsClean() && linked.Untouched());

    linked.bench.env.schema.connect = TestConnect::AlwaysMake;
    REQUIRE(linked.Drag(head, linked.Body(Lone)));
    CHECK(linked.HasEdge(Entry, Lone) && !linked.HasEdge(Entry, StateA));
}

TEST(GraphView_RelinkNeedsAnEditableGraph) {
    RelinkBench linked;
    REQUIRE(linked.AddLateNode() && linked.Start());
    const Vec2 head = linked.End(StateA, StateB, true, true);
    REQUIRE(linked.Canvas().HitTestGraph(head).kind == GraphHitKind::ArrowEnd);
    REQUIRE(linked.MakeReadOnly());
    CHECK(linked.Canvas().HitTestGraph(head).kind != GraphHitKind::ArrowEnd);
    REQUIRE(linked.Down(head));
    CHECK(!linked.Canvas().IsRelinking());
    REQUIRE(linked.Up(head));
}

} // namespace graph_relink_gesture_tests_file
