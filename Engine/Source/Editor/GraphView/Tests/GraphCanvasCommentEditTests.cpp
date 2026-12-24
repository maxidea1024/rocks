#include "GraphCommentTestBench.h"
#include "GraphViewTestLogs.h"

#include <TestSupport/Test.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 캔버스 주석 고치기 시험이다(Docs/Design/NodeGraph 11.4.12절 NG6b2): 가장자리로 크기
// 바꾸기(GD-V94), 이름 고치기(GD-V95), 말풍선(GD-V96), 주석 메뉴(GD-V98), 자리별 커서.

using namespace rocks;

namespace graph_canvas_comment_edit_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::comment;
using editor::GraphCanvas;
using editor::GraphViewTransform;
using editor::test::GraphViewTestLogs;

namespace {

constexpr Vec2 OuterEnd = OuterPlace + OuterSize;
// 상자 오른쪽 아래 모서리와 왼쪽 변에서 잡는 점이다(가장자리 10 안쪽).
constexpr Vec2 CornerGrab = OuterEnd - Vec2{4, 4};
constexpr Vec2 LeftGrab{OuterPlace.x + 4, OuterPlace.y + 200};

// 열린 주석 메뉴에서 이름이 label인 항목이다(없으면 null).
ui::MenuRow* CommentMenuRow(GraphCanvas& canvas, StringView label) noexcept {
    ui::MenuPanel* panel = canvas.OpenedContextMenu();
    if (panel == nullptr) {
        return nullptr;
    }

    for (usize index = 0; index < panel->ChildCount(); ++index) {
        ui::Element* child = panel->ChildAt(index);
        if (child != nullptr && child->IsA<ui::MenuRow>() &&
            ui::StaticElementCast<ui::MenuRow>(*child).LabelText() == label) {
            return &ui::StaticElementCast<ui::MenuRow>(*child);
        }
    }

    return nullptr;
}

} // namespace

// 가장자리를 끌면 크기만 바뀐다. 안의 것과 선택은 그대로이고 undo 하나다.
TEST(GraphView_CommentResize) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Guid nodes[] = {SampleAdd};
    canvas.SetSelection(nodes);
    REQUIRE(comment.Down(CornerGrab));
    REQUIRE(comment.MoveTo(CornerGrab + Vec2{30, 20}));
    REQUIRE(comment.MoveTo(CornerGrab + Vec2{70, 40}));
    CHECK(canvas.CommentResizeOpen());
    REQUIRE(comment.Up(CornerGrab + Vec2{70, 40}));
    // 크기를 16에 맞춘다: 352 + 70 → 416, 336 + 40 → 384.
    const Optional<Box2<float>> grown = comment.DocumentBox(OuterComment);
    REQUIRE(grown);
    CHECK(grown->min == OuterPlace && grown->Size() == Vec2(416, 384));
    CHECK(comment.model->lastTitle.View() == "Resize Comment");
    CHECK(comment.CommentAt(InnerComment, InnerPlace));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA));
    CHECK(comment.SelectionIs({SampleAdd}, {}));
    REQUIRE(comment.Undo());
    CHECK(!comment.model->CanUndo());

    // 왼쪽 변은 오른쪽 변을 제자리에 두고, 최소보다 줄지 않는다.
    REQUIRE(comment.Drag(LeftGrab, LeftGrab + Vec2{600, 50}));
    const Optional<Box2<float>> least = comment.DocumentBox(OuterComment);
    REQUIRE(least);
    CHECK(least->max == OuterEnd && least->Size() == Vec2(32, OuterSize.y));
    REQUIRE(comment.Undo());

    // Esc는 되돌리고 undo를 남기지 않는다.
    REQUIRE(comment.Down(CornerGrab) && comment.MoveTo(CornerGrab + Vec2{64, 0}));
    CHECK(comment.Key(input::Key::Escape));
    CHECK(!canvas.CommentResizeOpen());
    REQUIRE(comment.Up(CornerGrab + Vec2{64, 0}));
    CHECK(comment.DocumentBox(OuterComment)->Size() == OuterSize && !comment.model->CanUndo());

    // 움직이지 않은 누름은 고르기다.
    REQUIRE(comment.Click(CornerGrab));
    CHECK(comment.SelectionIs({}, {OuterComment}) && !comment.model->CanUndo());
}

// capture를 잃으면 노드 drag처럼 지금 크기로 끝낸다. 거부된 갱신은 한 번만 알린다.
TEST(GraphView_CommentResizeInterrupted) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    REQUIRE(comment.Down(CornerGrab) && comment.MoveTo(CornerGrab + Vec2{64, 0}));
    canvas.OnPointerCaptureLost(ui::PointerSource::Mouse, 0, 0);
    REQUIRE(comment.bench.Paint());
    CHECK(!canvas.CommentResizeOpen() && comment.model->InteractionOwner() == nullptr);
    CHECK(comment.DocumentBox(OuterComment)->Size() == OuterSize + Vec2(64, 0));

    comment.model->readOnly = true;
    const Vec2 corner = CornerGrab + Vec2{64, 0};
    REQUIRE(comment.Drag(corner, corner + Vec2{64, 0}));
    CHECK(comment.DocumentBox(OuterComment)->Size() == OuterSize + Vec2(64, 0));
}

TEST(GraphView_CommentCursor) {
    CommentBench comment;
    REQUIRE(comment.ok);
    const auto cursor = [&comment](Vec2 at) noexcept {
        return comment.Canvas().QueryMouseCursor(at);
    };
    CHECK(cursor(comment.Title(OuterComment)) == input::MouseCursor::Move);
    CHECK(cursor(CornerGrab) == input::MouseCursor::ResizeNorthWestSouthEast);
    CHECK(cursor(LeftGrab) == input::MouseCursor::ResizeHorizontal);
    CHECK(cursor({OuterPlace.x + 100, OuterEnd.y - 3}) == input::MouseCursor::ResizeVertical);
    CHECK(cursor({OuterEnd.x - 3, OuterPlace.y + 3}) ==
          input::MouseCursor::ResizeNorthEastSouthWest);
    CHECK(cursor({360, 340}) == input::MouseCursor::Arrow);
    CHECK(cursor(comment.Grab(SampleParamA)) == input::MouseCursor::Arrow);
    // 끄는 동안에는 상자 밖으로 나가도 잡은 자리의 커서다.
    REQUIRE(comment.Down(LeftGrab) && comment.MoveTo({5, 580}));
    CHECK(cursor({5, 580}) == input::MouseCursor::ResizeHorizontal);
    REQUIRE(comment.Up({5, 580}));
    // 고칠 수 없으면 화살표다.
    comment.model->readOnly = true;
    CHECK(cursor(comment.Title(InnerComment)) == input::MouseCursor::Arrow);
}

// 두 번 누르면 이름 칸이 열리고 글 전체가 골라진다. Enter가 확정이다.
TEST(GraphView_CommentRename) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    REQUIRE(comment.DoubleClick(comment.Title(OuterComment)));
    REQUIRE(canvas.RenamingComment() == OuterComment);
    ui::EditableTextBox* box = canvas.CommentRenameBox();
    REQUIRE(box != nullptr);
    CHECK(box->Editor().IsFocused() && box->Editor().SelectedText() == "Outer");
    // 제목 띠를 덮는다.
    const Optional<Box2<float>> title = canvas.CommentTitleBounds(OuterComment);
    REQUIRE(title);
    CHECK(box->GetGeometry().size.x == title->Size().x);
    CHECK(box->GetGeometry().size.y >= title->Size().y);

    // 캔버스 키(C·Delete)는 글 칸이 받는다. Shift+Enter는 새 줄이다.
    REQUIRE(comment.Type("Light"));
    REQUIRE(comment.Press(input::Key::C));
    CHECK(comment.DocumentCommentCount() == 2);
    REQUIRE(comment.Modifier(input::Key::LeftShift, true));
    REQUIRE(comment.Press(input::Key::Enter));
    REQUIRE(comment.Modifier(input::Key::LeftShift, false));
    REQUIRE(comment.Type("setup"));
    CHECK(comment.TextIs(OuterComment, "Outer"));
    REQUIRE(comment.Press(input::Key::Enter));
    CHECK(canvas.RenamingComment() == Guid{} && canvas.CommentRenameBox() == nullptr);
    CHECK(comment.TextIs(OuterComment, "Light\nsetup") && comment.CanvasFocused());
    CHECK(comment.model->lastTitle.View() == "Rename Comment");
    REQUIRE(comment.Undo());
    CHECK(comment.TextIs(OuterComment, "Outer") && !comment.model->CanUndo());

    // 같은 글이면 undo가 없다.
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    CHECK(comment.Key(input::Key::F2));
    REQUIRE(canvas.RenamingComment() == OuterComment);
    REQUIRE(comment.Press(input::Key::Enter));
    CHECK(canvas.RenamingComment() == Guid{} && !comment.model->CanUndo());

    // Esc는 버린다.
    CHECK(canvas.RenameComment(OuterComment));
    REQUIRE(comment.bench.Paint() && comment.Type("Dropped"));
    REQUIRE(comment.Press(input::Key::Escape));
    CHECK(canvas.RenamingComment() == Guid{} && comment.CanvasFocused());
    CHECK(comment.TextIs(OuterComment, "Outer") && !comment.model->CanUndo());

    // 다른 곳을 누르면(초점 잃음) 확정이다.
    CHECK(canvas.RenameComment(InnerComment));
    REQUIRE(comment.bench.Paint() && comment.Type("Core"));
    REQUIRE(comment.Click(CommentEmptyPoint));
    CHECK(canvas.RenamingComment() == Guid{} && comment.TextIs(InnerComment, "Core"));
}

// 고치는 도중에 그래프를 바꾸면 확정하고, 주석이 사라지면 버린다. 고칠 수 없으면 열리지 않는다.
TEST(GraphView_CommentRenameInterrupted) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    GraphCanvas& canvas = comment.Canvas();
    CHECK(canvas.RenameComment(OuterComment));
    REQUIRE(comment.bench.Paint() && comment.Type("Moved"));
    REQUIRE(canvas.SetGraph(SampleCollapsed) && comment.bench.Paint());
    CHECK(canvas.RenamingComment() == Guid{} && comment.TextIs(OuterComment, "Moved"));
    REQUIRE(canvas.SetGraph(SampleMain) && comment.bench.Paint());

    CHECK(canvas.RenameComment(InnerComment));
    REQUIRE(comment.bench.Paint());
    GraphCommandList list(comment.bench.env.allocator);
    REQUIRE(list.RemoveComment(SampleMain, InnerComment));
    REQUIRE(comment.bench.model->Execute(list, Invariant("Remove")).IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.RenamingComment() == Guid{} && canvas.CommentRenameBox() == nullptr);

    CHECK(!canvas.RenameComment(InnerComment));
    canvas.ClearSelection();
    CHECK(!canvas.CanRenameComment() && !comment.Key(input::Key::F2));
    comment.model->readOnly = true;
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    CHECK(!canvas.CanRenameComment() && !canvas.RenameComment(OuterComment));
    REQUIRE(comment.DoubleClick(comment.Title(OuterComment)));
    CHECK(canvas.RenamingComment() == Guid{});
}

// 메뉴로 만들어도 이름 칸이 초점을 쥔다. 축소한 보기에서도 글자는 12 px보다 작아지지 않는다.
TEST(GraphView_CommentRenameAfterCreate) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    REQUIRE(comment.RightClick(CommentEmptyPoint));
    REQUIRE(comment.MenuEntry("New Comment", true));
    const Guid created = comment.OnlySelectedComment();
    REQUIRE(canvas.RenamingComment() == created && canvas.CommentRenameBox() != nullptr);
    CHECK(canvas.CommentRenameBox()->Editor().IsFocused());
    REQUIRE(comment.Type("Notes") && comment.Press(input::Key::Enter));
    CHECK(comment.TextIs(created, "Notes"));
    // 만들기와 이름은 undo 둘이다.
    REQUIRE(comment.Undo());
    CHECK(comment.TextIs(created, "Comment"));
    REQUIRE(comment.Undo());
    CHECK(comment.DocumentCommentCount() == 2 && !comment.model->CanUndo());

    GraphViewTransform far;
    REQUIRE(far.ZoomAbout({0, 0}, -8, false));
    canvas.SetView(far);
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.RenameComment(OuterComment));
    REQUIRE(comment.bench.Paint());
    const ui::EditableTextBox* box = canvas.CommentRenameBox();
    REQUIRE(box != nullptr);
    CHECK(box->GetGeometry().render.m00 * box->Editor().FontSize() > 11.9f);
}

TEST(GraphView_CommentBubble) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    REQUIRE(comment.SetBubble(OuterComment, true));
    // 1:1에서는 없고, 축소하면 확대율과 상관없는 크기다.
    CHECK(canvas.CommentBubbleSize(OuterComment) == Vec2{});
    GraphViewTransform view;
    REQUIRE(view.ZoomAbout({0, 0}, -6, false));
    REQUIRE(view.Detail() <= editor::GraphDetail::Medium);
    canvas.SetView(view);
    REQUIRE(comment.bench.Paint());
    const Vec2 bubble = canvas.CommentBubbleSize(OuterComment);
    CHECK(bubble.x > 0 && bubble.y > 0);
    CHECK(canvas.CommentBubbleSize(InnerComment) == Vec2{});
    REQUIRE(view.ZoomAbout({0, 0}, -2, false));
    canvas.SetView(view);
    REQUIRE(comment.bench.Paint());
    CHECK(canvas.CommentBubbleSize(OuterComment) == bubble);
    REQUIRE(comment.SetBubble(OuterComment, false));
    CHECK(canvas.CommentBubbleSize(OuterComment) == Vec2{});
}

TEST(GraphView_CommentContextMenu) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Guid nodes[] = {SampleAdd};
    canvas.SetSelection(nodes);
    // 고르지 않은 주석이면 그것 하나로 고른다. 정리 항목은 안의 노드를 다룬다.
    REQUIRE(comment.RightClick(comment.Title(OuterComment)));
    REQUIRE(canvas.ContextMenuOpen());
    CHECK(comment.SelectionIs({}, {OuterComment}));
    CHECK(CommentMenuRow(canvas, "Delete") != nullptr);
    CHECK(CommentMenuRow(canvas, "Alignment") != nullptr);
    CHECK(CommentMenuRow(canvas, "Auto Arrange") != nullptr);
    CHECK(CommentMenuRow(canvas, "Break Node Link(s)") == nullptr);
    ui::MenuRow* rename = CommentMenuRow(canvas, "Rename");
    REQUIRE(rename != nullptr);
    rename->Invoke();
    REQUIRE(comment.bench.Paint());
    CHECK(!canvas.ContextMenuOpen() && canvas.RenamingComment() == OuterComment);
    REQUIRE(canvas.CommentRenameBox() != nullptr);
    CHECK(canvas.CommentRenameBox()->Editor().IsFocused());
    REQUIRE(comment.Press(input::Key::Escape));

    // 노드와 함께 골랐으면 선택을 지키고 정렬 항목이 있다.
    const Guid outer[] = {OuterComment};
    canvas.SetSelection(nodes, outer);
    REQUIRE(comment.RightClick(comment.Title(OuterComment)));
    CHECK(comment.SelectionIs({SampleAdd}, {OuterComment}));
    CHECK(CommentMenuRow(canvas, "Alignment") != nullptr);
    canvas.CloseContextMenu();

    // 읽기 전용이면 고치는 항목이 없다. 없는 주석은 열지 않는다.
    comment.model->readOnly = true;
    (void)canvas.OpenCommentContextMenu(OuterComment, OuterPlace);
    CHECK(CommentMenuRow(canvas, "Rename") == nullptr);
    CHECK(CommentMenuRow(canvas, "Delete") == nullptr);
    canvas.CloseContextMenu();
    const Result<void> missing = canvas.OpenCommentContextMenu(Id(99), OuterPlace);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

} // namespace graph_canvas_comment_edit_tests_file
