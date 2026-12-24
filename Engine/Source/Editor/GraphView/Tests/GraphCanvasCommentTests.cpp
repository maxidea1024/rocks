#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 캔버스 주석 상자 시험이다(Docs/Design/NodeGraph 11.4.12절 NG6b1): 화면 맞추기와 적중(GD-V90·V91),
// 노드와 함께 고르기(GD-V89), C와 메뉴로 만들기(GD-V92), 내용과 함께 옮기기(GD-V93 — Shift·Group
// Mode·Esc·undo 하나), marquee, 지우기·방향키, 읽기 전용, 주석 아래 연결선.

using namespace rocks;

namespace graph_canvas_comment_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphActionMenu;
using editor::GraphCanvas;
using editor::GraphCommentZone;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

namespace {

// 큰 상자(표본 주석)가 작은 상자와 ParamB를 담고, 작은 상자가 ParamA를 담는다. Add는 밖이고 그 밖의
// 노드는 화면 밖이다(1:1 보기).
constexpr Guid OuterComment = SampleComment;
constexpr Guid InnerComment = Id(41);
constexpr Vec2 OuterPlace{32, 32};
constexpr Vec2 OuterSize{352, 336};
constexpr Vec2 InnerPlace{64, 80};
constexpr Vec2 InnerSize{288, 160};
constexpr Vec2 CommentPlaceA{96, 128};
constexpr Vec2 CommentPlaceB{96, 256};
constexpr Vec2 CommentPlaceAdd{496, 96};
constexpr Vec2 CommentFarOrigin{3200, 3200};
constexpr float CommentFarSpacing = 400;
constexpr Vec2 CommentEmptyPoint{700, 560};
// 제목에서 잡는 자리의 x다(가장자리와 글자 시작을 넘은 곳).
constexpr float TitleGrabX = 40;
constexpr Vec2 CommentNodeInset{12, 6};
// 한 줄 제목 띠의 가장 낮은 높이다(글꼴 18과 위아래 여백 14).
constexpr float CommentTitleMinHeight = 28;

Vec2 CommentPlaceFor(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return CommentPlaceA;
    }

    if (node == SampleParamB) {
        return CommentPlaceB;
    }

    if (node == SampleAdd) {
        return CommentPlaceAdd;
    }

    return {CommentFarOrigin.x + CommentFarSpacing * static_cast<float>(index), CommentFarOrigin.y};
}

struct CommentBench {
    CommentBench() noexcept {
        ok = Setup();
    }

    bool Setup() noexcept {
        GraphLayout& layout = bench.sample.layout.graphs[0];
        usize index = 0;
        for (NodeLayout& node : layout.nodes) {
            node.position = CommentPlaceFor(node.node, index++);
        }

        CommentBox& outer = layout.comments[0];
        outer.position = OuterPlace;
        outer.size = OuterSize;
        CommentBox inner(bench.env.allocator);
        inner.id = InnerComment;
        inner.position = InnerPlace;
        inner.size = InnerSize;
        inner.color = LinearColor(0.1f, 0.2f, 0.4f, 0.5f);
        if (!outer.text.TryAssign("Outer") || !inner.text.TryAssign("Inner") ||
            !layout.comments.TryPushBack(Move(inner)) || !bench.Make()) {
            return false;
        }

        auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(bench.env.allocator,
                                                                bench.env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        bench.canvas->SetOnContextMenu({});
        if (!bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        bench.canvas->SetOnSelectionChanged(
            GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept { ++changes; }));
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 주석 제목 띠에서 잡는 패널 점이다.
    Vec2 Title(Guid comment) noexcept {
        const Optional<Box2<float>> box = bench.canvas->CommentTitleBounds(comment);
        return box ? bench.canvas->View().GraphToPanel(
                         {box->min.x + TitleGrabX, (box->min.y + box->max.y) / 2 + 2})
                   : Vec2{-1, -1};
    }

    Vec2 Grab(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() + CommentNodeInset)
                   : Vec2{-1, -1};
    }

    // 노드 핀 위젯 가운데 패널 점이다.
    Vec2 PinPoint(Guid node, bool input) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        return rows.IsEmpty() ? Vec2{-1, -1}
                              : bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                                  rows[0].widget.Center());
    }

    bool Down(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Left);
    }

    bool MoveTo(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Click(Vec2 at) noexcept {
        return Down(at) && Up(at);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && MoveTo(to) && Up(to);
    }

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(PointerEventType::Up, at, input::MouseButton::Right) && bench.Paint();
    }

    bool Modifier(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    bool Key(input::Key key) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    bool Undo() noexcept {
        return model->Undo().IsSuccess() && bench.Paint();
    }

    bool SelectionIs(std::initializer_list<Guid> nodes,
                     std::initializer_list<Guid> comments) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size() ||
            bench.canvas->SelectedComments().Count() != comments.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        for (const Guid& comment : comments) {
            if (!bench.canvas->IsCommentSelected(comment)) {
                return false;
            }
        }

        return true;
    }

    // 문서 배치의 노드 자리다.
    bool NodeAt(Guid node, Vec2 expected) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const NodeLayout& entry : read.Value().Layout().graphs[0].nodes) {
            if (entry.node == node) {
                return entry.position == expected;
            }
        }

        return false;
    }

    // 문서의 주석 상자다(없으면 비었다).
    Optional<Box2<float>> DocumentBox(Guid comment) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
            if (entry.id == comment) {
                return Box2<float>(entry.position, entry.position + entry.size);
            }
        }

        return {};
    }

    bool CommentAt(Guid comment, Vec2 expected) noexcept {
        const Optional<Box2<float>> box = DocumentBox(comment);
        return box && box->min == expected;
    }

    usize DocumentCommentCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().Layout().graphs[0].comments.Size() : 0;
    }

    // 고른 주석 하나의 id다(하나가 아니면 0).
    Guid OnlySelectedComment() noexcept {
        const OrderedSet<Guid>& selected = bench.canvas->SelectedComments();
        if (selected.Count() != 1) {
            return Guid{};
        }

        for (const Guid& comment : selected) {
            return comment;
        }

        return Guid{};
    }

    bool SetComment(Guid comment, Vec2 position, bool moveContents) noexcept {
        GraphCommandList list(bench.env.allocator);
        {
            auto read = model->Read();
            if (!read) {
                return false;
            }

            for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
                if (!(entry.id == comment)) {
                    continue;
                }

                CommentBox changed(bench.env.allocator);
                if (!CloneCommentBox(entry, changed)) {
                    return false;
                }

                changed.position = position;
                changed.moveContents = moveContents;
                if (!list.SetComment(SampleMain, changed)) {
                    return false;
                }
            }
        }

        return bench.model->Execute(list, Invariant("Set")).IsSuccess() && bench.Paint();
    }

    bool HasEdge(Guid from, Guid to, Name toPin) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
            if (edge.fromNode == from && edge.toNode == to && edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    // 열린 메뉴에서 이름이 name인 항목이 있으면 실행한다(choose가 거짓이면 있는지만 본다).
    bool MenuEntry(StringView name, bool choose) noexcept {
        GraphActionMenu* menu = bench.canvas->OpenedActionMenu();
        if (menu == nullptr) {
            return false;
        }

        for (usize index = 0; index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == name) {
                return !choose || (menu->ChooseEntry(index) && bench.Paint());
            }
        }

        return false;
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    uint32 changes = 0;
    bool ok = false;
};

} // namespace

TEST(GraphView_CommentShownAndHit) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    REQUIRE(canvas.CommentElementCount() == 2);
    const Optional<Box2<float>> outer = canvas.CommentBounds(OuterComment);
    REQUIRE(outer);
    CHECK(outer->min == OuterPlace && outer->Size() == OuterSize);
    const Optional<Box2<float>> title = canvas.CommentTitleBounds(OuterComment);
    REQUIRE(title);
    CHECK(title->Size().y > CommentTitleMinHeight && title->max.y < InnerPlace.y);

    const GraphHit onTitle = canvas.HitTestGraph(comment.Title(OuterComment));
    CHECK(onTitle.kind == GraphHitKind::Comment && onTitle.comment == OuterComment &&
          onTitle.zone == GraphCommentZone::Title);
    // 안에 든 상자의 제목은 안쪽 것이다(위에 그린다).
    const GraphHit onInner = canvas.HitTestGraph(comment.Title(InnerComment));
    CHECK(onInner.comment == InnerComment && onInner.zone == GraphCommentZone::Title);
    // 가장자리와 모서리다.
    const Vec2 outerEnd = OuterPlace + OuterSize;
    CHECK(canvas.HitTestGraph(outerEnd - Vec2{3, 3}).zone == GraphCommentZone::BottomRight);
    CHECK(canvas.HitTestGraph({outerEnd.x - 3, 220}).zone == GraphCommentZone::Right);
    // 몸통은 적중이 없고 노드는 주석보다 앞선다.
    CHECK(canvas.HitTestGraph({outerEnd.x - 20, 340}).kind == GraphHitKind::None);
    const GraphHit onNode = canvas.HitTestGraph(comment.Grab(SampleParamA));
    CHECK(onNode.kind == GraphHitKind::Node && onNode.node == SampleParamA);

    // 다른 그래프로 가면 그 그래프의 주석만 보인다.
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.CommentElementCount() == 0);
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.CommentElementCount() == 2);
}

TEST(GraphView_CommentSelect) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();

    // 제목 클릭은 그 주석만 고르고 알림은 한 번이다.
    REQUIRE(comment.Click(comment.Grab(SampleParamA)));
    CHECK(comment.SelectionIs({SampleParamA}, {}));
    const uint32 before = comment.changes;
    REQUIRE(comment.Click(comment.Title(OuterComment)));
    CHECK(comment.SelectionIs({}, {OuterComment}));
    CHECK(comment.changes == before + 1);

    // Shift는 종류와 상관없이 더하고 Ctrl은 뒤집는다.
    REQUIRE(comment.Modifier(input::Key::LeftShift, true));
    REQUIRE(comment.Click(comment.Grab(SampleParamA)));
    REQUIRE(comment.Modifier(input::Key::LeftShift, false));
    CHECK(comment.SelectionIs({SampleParamA}, {OuterComment}));
    REQUIRE(comment.Modifier(input::Key::LeftControl, true));
    REQUIRE(comment.Click(comment.Title(OuterComment)));
    REQUIRE(comment.Modifier(input::Key::LeftControl, false));
    CHECK(comment.SelectionIs({SampleParamA}, {}));

    // 빈 곳 클릭은 둘 다 비운다. 몸통 클릭도 빈 곳이다.
    const Guid nodes[] = {SampleParamA};
    const Guid comments[] = {OuterComment, InnerComment, Id(99)};
    canvas.SetSelection(nodes, comments);
    CHECK(comment.SelectionIs({SampleParamA}, {OuterComment, InnerComment}));
    REQUIRE(comment.Click({360, 340}));
    CHECK(comment.SelectionIs({}, {}));

    // 노드만 받는 SetSelection은 주석 선택을 비우고, 모두 고르기는 주석도 고른다.
    canvas.SetSelection({}, comments);
    canvas.SetSelection(nodes);
    CHECK(comment.SelectionIs({SampleParamA}, {}));
    canvas.SelectAll();
    CHECK(canvas.SelectedComments().Count() == 2);
    CHECK(canvas.Selection().Count() == comment.bench.sample.Main().nodes.Size());
}

TEST(GraphView_CommentMarquee) {
    CommentBench comment;
    REQUIRE(comment.ok);

    // 몸통에서 시작한 marquee는 안의 노드만 고른다(제목 띠에 닿지 않았다).
    REQUIRE(comment.Drag({364, 340}, {90, 150}));
    CHECK(comment.SelectionIs({SampleParamA, SampleParamB}, {}));
    // 제목 띠에 닿으면 그 주석도 고른다. 끄는 동안 테두리만 먼저 보인다.
    REQUIRE(comment.Down({10, 10}) && comment.MoveTo({200, 60}));
    CHECK(comment.Canvas().CommentShownSelected(OuterComment));
    CHECK(comment.Canvas().SelectedComments().IsEmpty());
    REQUIRE(comment.Up({200, 60}));
    CHECK(comment.SelectionIs({}, {OuterComment}));
}

TEST(GraphView_CommentCreate) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();

    // 선택이 없으면 커서 자리에 기본 크기다.
    REQUIRE(comment.MoveTo({500, 400}));
    CHECK(canvas.CanCreateComment());
    CHECK(comment.Key(input::Key::C));
    CHECK(comment.model->lastTitle.View() == "Create Comment");
    CHECK(comment.DocumentCommentCount() == 3);
    const Guid created = comment.OnlySelectedComment();
    REQUIRE(!(created == Guid{}) && canvas.Selection().IsEmpty());
    const Optional<Box2<float>> box = comment.DocumentBox(created);
    REQUIRE(box);
    CHECK(box->min == Vec2(496, 400) && box->Size() == Vec2(400, 100));
    CHECK(canvas.CommentElementCount() == 3);
    // 만든 상자는 고른 테두리로 보인다.
    CHECK(canvas.CommentShownSelected(created) && !canvas.CommentShownSelected(OuterComment));
    REQUIRE(comment.Undo());
    CHECK(comment.DocumentCommentCount() == 2 && canvas.CommentElementCount() == 2);
    CHECK(canvas.SelectedComments().IsEmpty() && !comment.model->CanUndo());

    // 선택이 있으면 노드와 주석을 모두 감싼다.
    const Guid nodes[] = {SampleAdd};
    const Guid comments[] = {InnerComment};
    canvas.SetSelection(nodes, comments);
    CHECK(canvas.CreateComment());
    REQUIRE(comment.bench.Paint());
    const Optional<Box2<float>> around = comment.DocumentBox(comment.OnlySelectedComment());
    const Optional<Box2<float>> add = canvas.NodeBounds(SampleAdd);
    REQUIRE(around && add);
    CHECK(around->min.x <= InnerPlace.x - 50 && around->min.y <= InnerPlace.y - 50);
    CHECK(around->max.x >= add->max.x + 50);
    CHECK(around->max.y >= InnerPlace.y + InnerSize.y + 50);
    REQUIRE(comment.Undo());

    // 실행이 거부되면 아무것도 바뀌지 않는다. 읽기 전용이면 꺼진다.
    comment.model->refuseExecutes = true;
    CHECK(!canvas.CreateComment());
    comment.model->refuseExecutes = false;
    comment.model->readOnly = true;
    CHECK(!canvas.CanCreateComment() && !comment.Key(input::Key::C) && !canvas.CreateComment());
    CHECK(comment.DocumentCommentCount() == 2 && !comment.model->CanUndo());
}

TEST(GraphView_CommentCreateFromMenu) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    // 오른쪽 클릭은 선택을 바꾸지 않고, 고른 것이 있으면 항목이 달라진다.
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    REQUIRE(comment.RightClick(CommentEmptyPoint));
    CHECK(comment.SelectionIs({}, {OuterComment}));
    CHECK(comment.MenuEntry("Create Comment from Selection", false));
    CHECK(!comment.MenuEntry("New Comment", false));
    canvas.CloseActionMenu();
    canvas.ClearSelection();
    REQUIRE(comment.bench.Paint());

    REQUIRE(comment.RightClick(CommentEmptyPoint));
    REQUIRE(canvas.ActionMenuOpen());
    REQUIRE(comment.MenuEntry("New Comment", true));
    CHECK(!canvas.ActionMenuOpen());
    CHECK(comment.CommentAt(comment.OnlySelectedComment(), {704, 560}));
    REQUIRE(comment.Undo());

    // 핀에서 끌어 연 메뉴에는 없다(노드만 고른다).
    REQUIRE(comment.Drag(comment.PinPoint(SampleParamB, false), CommentEmptyPoint));
    REQUIRE(canvas.ActionMenuOpen());
    CHECK(!comment.MenuEntry("New Comment", false));
}

// 제목을 끌면 완전히 안에 든 것이 모두 함께 움직이고 undo 하나다.
TEST(GraphView_CommentDragContents) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Vec2 grab = comment.Title(OuterComment);
    const Vec2 step{64, 32};
    REQUIRE(comment.Down(grab));
    REQUIRE(comment.MoveTo(grab + step / 2));
    REQUIRE(comment.MoveTo(grab + step));
    CHECK(canvas.NodeDragOpen());
    REQUIRE(comment.Up(grab + step));
    CHECK(comment.SelectionIs({}, {OuterComment}));
    CHECK(comment.CommentAt(OuterComment, OuterPlace + step));
    CHECK(comment.CommentAt(InnerComment, InnerPlace + step));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA + step));
    CHECK(comment.NodeAt(SampleParamB, CommentPlaceB + step));
    CHECK(comment.NodeAt(SampleAdd, CommentPlaceAdd));
    const Optional<Box2<float>> shown = canvas.CommentBounds(InnerComment);
    REQUIRE(shown);
    CHECK(shown->min == InnerPlace + step);
    REQUIRE(comment.Undo());
    CHECK(comment.CommentAt(OuterComment, OuterPlace) &&
          comment.CommentAt(InnerComment, InnerPlace));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA) && !comment.model->CanUndo());

    // 다시 하기도 모두 함께다.
    REQUIRE(comment.model->Redo().IsSuccess() && comment.bench.Paint());
    CHECK(comment.CommentAt(OuterComment, OuterPlace + step));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA + step));
    REQUIRE(comment.Undo());

    // 안의 노드를 함께 골랐어도 한 번만 움직인다.
    const Guid nodes[] = {SampleParamA, SampleAdd};
    const Guid comments[] = {OuterComment};
    canvas.SetSelection(nodes, comments);
    REQUIRE(comment.Drag(comment.Title(OuterComment), comment.Title(OuterComment) + step));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA + step));
    CHECK(comment.NodeAt(SampleAdd, CommentPlaceAdd + step));
    CHECK(comment.SelectionIs({SampleParamA, SampleAdd}, {OuterComment}));
    REQUIRE(comment.Undo());

    // Esc는 모두 되돌리고 undo를 남기지 않는다.
    REQUIRE(comment.Down(grab) && comment.MoveTo(grab + step));
    CHECK(comment.CommentAt(OuterComment, OuterPlace + step));
    CHECK(comment.Key(input::Key::Escape));
    CHECK(comment.CommentAt(OuterComment, OuterPlace) &&
          comment.NodeAt(SampleParamA, CommentPlaceA));
    REQUIRE(comment.Up(grab + step));
    CHECK(!comment.model->CanUndo());
}

// Shift를 누르고 끌기 시작하거나 Group Mode를 끄면 상자만 움직인다.
TEST(GraphView_CommentDragBoxOnly) {
    CommentBench comment;
    REQUIRE(comment.ok);
    const Vec2 step{64, 32};
    const Vec2 grab = comment.Title(OuterComment);
    REQUIRE(comment.Modifier(input::Key::LeftShift, true));
    REQUIRE(comment.Drag(grab, grab + step));
    REQUIRE(comment.Modifier(input::Key::LeftShift, false));
    CHECK(comment.CommentAt(OuterComment, OuterPlace + step));
    CHECK(comment.CommentAt(InnerComment, InnerPlace));
    CHECK(comment.NodeAt(SampleParamB, CommentPlaceB));
    REQUIRE(comment.Undo());

    REQUIRE(comment.SetComment(OuterComment, OuterPlace, false));
    REQUIRE(comment.Click(CommentEmptyPoint));
    REQUIRE(comment.Drag(grab, grab + step));
    CHECK(comment.CommentAt(OuterComment, OuterPlace + step));
    CHECK(comment.CommentAt(InnerComment, InnerPlace));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA));
}

TEST(GraphView_CommentKeys) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Guid outer[] = {OuterComment};

    // 방향키도 내용을 함께 옮긴다.
    canvas.SetSelection({}, outer);
    CHECK(comment.Key(input::Key::Right));
    CHECK(comment.model->lastTitle.View() == "Nudge Comment");
    CHECK(comment.CommentAt(OuterComment, OuterPlace + Vec2{16, 0}));
    CHECK(comment.CommentAt(InnerComment, InnerPlace + Vec2{16, 0}));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA + Vec2{16, 0}));
    REQUIRE(comment.Undo());

    // 지우면 상자만 없어지고 안의 것은 남는다.
    CHECK(comment.Key(input::Key::Delete));
    CHECK(comment.model->lastTitle.View() == "Delete Comment");
    CHECK(!comment.DocumentBox(OuterComment) && comment.DocumentBox(InnerComment));
    CHECK(canvas.SelectedComments().IsEmpty() && canvas.CommentElementCount() == 1);
    CHECK(comment.NodeAt(SampleParamB, CommentPlaceB));
    REQUIRE(comment.Undo());
    CHECK(canvas.CommentElementCount() == 2 && !comment.model->CanUndo());

    // 노드와 함께 지우면 undo 하나다.
    const Guid nodes[] = {SampleParamA};
    canvas.SetSelection(nodes, outer);
    CHECK(comment.Key(input::Key::Delete));
    CHECK(comment.model->lastTitle.View() == "Delete Node");
    CHECK(!comment.DocumentBox(OuterComment) && canvas.FindNodeElement(SampleParamA) == nullptr);
    REQUIRE(comment.Undo());
    CHECK(comment.DocumentBox(OuterComment) && canvas.FindNodeElement(SampleParamA) != nullptr);

    // 지우고 잇기는 주석을 그냥 지운다(노드가 없어도, 함께 있어도).
    canvas.SetSelection({}, outer);
    CHECK(canvas.DeleteSelectionAndReconnect().IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(!comment.DocumentBox(OuterComment));
    REQUIRE(comment.Undo());
    canvas.SetSelection(nodes, outer);
    CHECK(canvas.DeleteSelectionAndReconnect().IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(!comment.DocumentBox(OuterComment) && canvas.FindNodeElement(SampleParamA) == nullptr);
    REQUIRE(comment.Undo());

    // Home은 고른 주석에 맞춘다.
    canvas.SetSelection({}, outer);
    CHECK(comment.Key(input::Key::Home));
    const Vec2 center = canvas.View().GraphToPanel(OuterPlace + OuterSize / 2);
    CHECK(math::Abs(center.x - editor::test::CanvasViewport.x / 2) < 1.0f);
    CHECK(math::Abs(center.y - editor::test::CanvasViewport.y / 2) < 1.0f);
}

TEST(GraphView_CommentReadOnly) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    comment.model->readOnly = true;

    // 고르기는 되고 옮기기·지우기·방향키는 되지 않는다.
    const Vec2 grab = comment.Title(OuterComment);
    REQUIRE(comment.Drag(grab, grab + Vec2{64, 32}));
    CHECK(comment.SelectionIs({}, {OuterComment}));
    CHECK(!comment.Key(input::Key::Delete));
    (void)comment.Key(input::Key::Right);
    CHECK(comment.CommentAt(OuterComment, OuterPlace));
    CHECK(canvas.CommentElementCount() == 2 && !comment.model->CanUndo());
}

// 주석 제목 아래를 지나는 연결선은 Alt 누름으로 끊는다. 수식키가 없으면 주석을 고른다.
TEST(GraphView_CommentWireBeneath) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Name pin = comment.bench.env.pinA;
    REQUIRE(comment.HasEdge(SampleParamA, SampleAdd, pin));
    const Vec2 middle =
        (comment.PinPoint(SampleParamA, false) + comment.PinPoint(SampleAdd, true)) / 2;
    const Optional<Box2<float>> title = canvas.CommentTitleBounds(InnerComment);
    REQUIRE(title);
    // 두 번 접힌 곡선은 두 핀의 가운데를 지난다. 그 점이 제목 띠에 오게 옮긴다.
    REQUIRE(
        comment.SetComment(InnerComment, middle - Vec2{TitleGrabX, title->Size().y / 2 + 2}, true));
    const GraphHit hit = canvas.HitTestGraph(middle);
    CHECK(hit.kind == GraphHitKind::Comment && hit.zone == GraphCommentZone::Title);
    REQUIRE(comment.Click(middle));
    CHECK(comment.SelectionIs({}, {InnerComment}));
    CHECK(comment.HasEdge(SampleParamA, SampleAdd, pin));

    REQUIRE(comment.Modifier(input::Key::LeftAlt, true));
    REQUIRE(comment.Click(middle));
    REQUIRE(comment.Modifier(input::Key::LeftAlt, false));
    CHECK(!comment.HasEdge(SampleParamA, SampleAdd, pin));
}

// 읽기가 한 번 실패해도 상자와 선택은 남고, 다시 읽을 수 있으면 모은 변경을 따라잡는다.
TEST(GraphView_CommentReadFailureRecovers) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    GraphCanvas& canvas = comment.Canvas();
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    GraphCommandList list(comment.bench.env.allocator);
    REQUIRE(list.RemoveComment(SampleMain, InnerComment));
    comment.model->failReads = true;
    REQUIRE(comment.bench.model->Execute(list, Invariant("Remove")).IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.CommentElementCount() == 2 && comment.SelectionIs({}, {OuterComment}));

    comment.model->failReads = false;
    canvas.InvalidateArrangement();
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.CommentElementCount() == 1 && comment.SelectionIs({}, {OuterComment}));
    CHECK(canvas.CommentShownSelected(OuterComment));
}

} // namespace graph_canvas_comment_tests_file
