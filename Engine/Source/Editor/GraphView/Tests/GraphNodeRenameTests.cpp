#include "../../../Runtime/NodeGraph/Tests/NodeGraphNameTestSupport.h"
#include "../../../Runtime/UiFramework/Tests/TextInputTestSupport.h"
#include "GraphNavigationTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphTitleBar.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 노드 이름을 제자리에서 고치기 시험이다(Docs/Design/NodeGraph 11.4.21절): 여는 길(F2, 메뉴, 다시
// 누르기, 새 노드), 확정과 버리기, 규칙에 어긋난 이름, 고치는 도중에 바뀌는 것, 칸의 자리.

using namespace rocks;

namespace graph_node_rename_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

namespace {

// 노드가 없는 자리다.
constexpr Vec2 EmptySpot{704, 560};
// 끌기 문턱을 넘는 거리다.
constexpr Vec2 PastDragThreshold{40, 0};
// 노드 왼쪽 위에서 제목 글자 밖(아래쪽 핀 영역)까지의 거리다.
constexpr float BelowTitle = 4;
// 복제 시험이 쓰는 객체 등록부의 이름이다.
constexpr Guid RenameObjectContext = Id(0xC0118);
constexpr double RenameWait = ui::InlineEditDoubleSelectDelaySeconds;
constexpr double PartOfWait = RenameWait * 0.5;

// 복제는 고른 것을 클립보드에도 쓴다. 이 시험은 쓴 글을 읽지 않는다.
Result<void> AcceptClipboardText(StringView) noexcept {
    return Result<void>::Success();
}

struct NameBench {
    NameBench() noexcept : names(bench.env) {
        ok = Setup();
    }

    bool Setup() noexcept {
        if (!names.ready || !AddNamedNodes(bench.env, bench.sample) || !bench.Make()) {
            return false;
        }

        Allocator& allocator = bench.env.allocator;
        auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(allocator, allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        bench.canvas->SetOnContextMenu({});
        if (!bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 고르고 캔버스에 초점을 둔다.
    bool Select(Guid node) noexcept {
        const Guid only[] = {node};
        bench.canvas->SetSelection(only);
        return FocusCanvas() && bench.Paint();
    }

    bool FocusCanvas() noexcept {
        return static_cast<bool>(bench.app.SetFocus(0, *bench.canvas));
    }

    bool DropFocus() noexcept {
        return static_cast<bool>(bench.app.SetFocus(0, SharedPtr<ui::Element>{}));
    }

    bool CanvasFocused() noexcept {
        return bench.app.GetFocus(0).Get() == bench.canvas.Get();
    }

    // 제목 글자 가운데의 패널 점이다.
    Vec2 TitleOf(Guid node) noexcept {
        const editor::GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                       element->Layout().titleText.Center())
                   : Vec2{-1, -1};
    }

    bool Down(Vec2 at, uint8 clicks = 1) noexcept {
        ui::PointerEvent press{PointerEventType::Down, at};
        press.button = input::MouseButton::Left;
        press.clickCount = clicks;
        return static_cast<bool>(bench.app.RoutePointer(press));
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Click(Vec2 at, uint8 clicks = 1) noexcept {
        return Down(at, clicks) && Up(at);
    }

    bool Hold(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    bool Press(input::Key key) noexcept {
        return Hold(key, true) && Hold(key, false) && bench.Paint();
    }

    bool Type(StringView text) noexcept {
        for (const char character : text) {
            if (!bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(character)))) {
                return false;
            }
        }

        return bench.Paint();
    }

    bool Wait(double seconds) noexcept {
        bench.clock.Advance(seconds);
        bench.app.BeginFrame();
        return bench.Paint();
    }

    // 텍스트 입력 서비스를 붙인다. Compose 전에 부른다.
    bool UseTextInput() noexcept {
        auto made = SharedPtr<ui::CompletingTextInput>::TryMake(bench.env.allocator);
        if (!made || !bench.app.SetTextInputService(made.Value())) {
            return false;
        }

        textInput = made.Value();
        return true;
    }

    // 열린 칸의 글을 모두 지우고 "xy"까지 친 뒤 'z'를 조합하는 중으로 둔다.
    bool Compose(ui::EditableTextBox* box) noexcept {
        if (box == nullptr || !Type("xy")) {
            return false;
        }

        ui::EditableText& editor = box->Editor();
        const char16_t composing[] = {u'z'};
        editor.BeginComposition();
        editor.SetText(2, 0, composing);
        editor.UpdateCompositionRange(2, 1);
        return editor.IsComposing() && editor.GetText() == "xy";
    }

    // node의 속성에 적힌 이름이 expected인지다(Test.NameUser도 읽는다).
    bool NameIs(Guid node, StringView expected) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const GraphNode& each : read.Value().View().FindGraph(SampleMain)->nodes) {
            if (each.id == node) {
                return ReadNameRecord(bench.env.allocator, each.properties.bytes.View()) ==
                       expected;
            }
        }

        return false;
    }

    // 고른 노드 하나다(하나가 아니면 0).
    Guid OnlySelected() noexcept {
        Guid only;
        if (bench.canvas->Selection().Count() == 1) {
            for (const Guid& node : bench.canvas->Selection()) {
                only = node;
            }
        }

        return only;
    }

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(PointerEventType::Up, at, input::MouseButton::Right) && bench.Paint();
    }

    // 열린 문맥 메뉴에서 이름이 label인 항목이다(없으면 null).
    ui::MenuRow* MenuRow(StringView label) noexcept {
        ui::MenuPanel* panel = bench.canvas->OpenedContextMenu();
        for (usize index = 0; panel != nullptr && index < panel->ChildCount(); ++index) {
            ui::MenuRow* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
            if (row != nullptr && row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    // 칸이 보이는 오류다. 칸이나 오류가 없으면 비었다.
    StringView Issue() noexcept {
        const ui::EditableTextBox* box = bench.canvas->NodeRenameBox();
        return box != nullptr && box->HasError() ? box->ErrorText().SourcePattern() : StringView();
    }

    bool IsClosed() noexcept {
        return bench.canvas->RenamingNode() == Guid{} && bench.canvas->NodeRenameBox() == nullptr;
    }

    GraphActionEntry NamedEntry() const noexcept {
        GraphActionEntry entry;
        entry.displayName = "Named";
        entry.nodeType = names.schema.named;
        return entry;
    }

    CanvasBench bench;
    NameEnv names;
    SharedPtr<GraphForwardingModel> model;
    SharedPtr<ui::CompletingTextInput> textInput;
    bool ok = false;
};

} // namespace

// F2가 이름 칸을 열고 글 전체를 고른다. Enter가 확정이고 이름을 가리키는 노드도 함께 바뀐다.
TEST(GraphView_NodeRename) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(name.Select(NamedAlpha));
    CHECK(canvas.CanRenameSelection());
    REQUIRE(name.Press(input::Key::F2));
    REQUIRE(canvas.RenamingNode() == NamedAlpha);
    const ui::EditableTextBox* box = canvas.NodeRenameBox();
    REQUIRE(box != nullptr);
    CHECK(box->Editor().IsFocused() && box->Editor().SelectedText() == "Alpha");

    REQUIRE(name.Type("Gamma"));
    CHECK(name.NameIs(NamedAlpha, "Alpha") && name.Issue().IsEmpty());
    REQUIRE(name.Press(input::Key::Enter));
    CHECK(name.IsClosed() && name.CanvasFocused());
    CHECK(name.NameIs(NamedAlpha, "Gamma") && name.NameIs(NameUserOfAlpha, "Gamma"));
    CHECK(name.model->lastTitle.View() == "Rename Node");
    REQUIRE(name.model->Undo().IsSuccess() && name.bench.Paint());
    CHECK(name.NameIs(NamedAlpha, "Alpha") && name.NameIs(NameUserOfAlpha, "alpha"));
    CHECK(!name.model->CanUndo());

    // 그대로 닫으면 undo가 없다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint());
    REQUIRE(name.Press(input::Key::Enter));
    CHECK(name.IsClosed() && !name.model->CanUndo());

    // Esc는 버린다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("Dropped"));
    REQUIRE(name.Press(input::Key::Escape));
    CHECK(name.IsClosed() && name.CanvasFocused());
    CHECK(name.NameIs(NamedAlpha, "Alpha") && !name.model->CanUndo());

    // 다른 곳을 누르면(초점 잃음) 확정이다.
    REQUIRE(canvas.RenameNode(NamedBeta) && name.bench.Paint() && name.Type("Delta"));
    REQUIRE(name.Click(EmptySpot));
    CHECK(name.IsClosed() && name.NameIs(NamedBeta, "Delta"));
}

// 어긋난 이름은 까닭을 보이고 Enter로 닫히지 않는다. 초점을 잃으면 버린다.
TEST(GraphView_NodeRenameIssues) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    struct IssueCase {
        StringView text;
        StringView issue;
    };

    const IssueCase cases[] = {
        {" ", "The name cannot be empty."},
        {"beta", "Another node already uses this name."},
        {"A/B", "The name cannot contain ''{Character}''."},
        {"reserved", "This name is reserved."},
        {"ABCDEFGHIJKLMNOPQ", "The name is too long."},
    };
    for (const IssueCase& expected : cases) {
        REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint());
        CHECK(name.Issue().IsEmpty());
        REQUIRE(name.Type(expected.text));
        CHECK(name.Issue() == expected.issue);
        REQUIRE(name.Press(input::Key::Enter));
        CHECK(canvas.RenamingNode() == NamedAlpha && name.Issue() == expected.issue);
        REQUIRE(canvas.NodeRenameBox() != nullptr);
        CHECK(canvas.NodeRenameBox()->Editor().IsFocused());
        REQUIRE(name.Click(EmptySpot));
        CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "Alpha") && !name.model->CanUndo());
    }

    // 바르게 고치면 오류가 사라지고 들어간다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("Beta"));
    CHECK(!name.Issue().IsEmpty());
    REQUIRE(name.Type("2"));
    CHECK(name.Issue().IsEmpty());
    REQUIRE(name.Press(input::Key::Enter));
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "Beta2"));
}

// 고칠 수 있는 노드 하나만 골랐을 때만 열린다.
TEST(GraphView_NodeRenameNeedsOneNamedNode) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(name.Select(NameUserOfAlpha));
    CHECK(!canvas.CanRenameSelection() && !canvas.CanRenameNode(NameUserOfAlpha));
    REQUIRE(name.Press(input::Key::F2));
    CHECK(!canvas.RenameNode(NameUserOfAlpha) && name.IsClosed());

    const Guid both[] = {NamedAlpha, NamedBeta};
    canvas.SetSelection(both);
    CHECK(!canvas.CanRenameSelection() && !canvas.RenameSelection());
    const Guid alpha[] = {NamedAlpha};
    const Guid comment[] = {SampleComment};
    canvas.SetSelection(alpha, comment);
    CHECK(!canvas.CanRenameSelection());
    canvas.SetSelection({}, comment);
    CHECK(canvas.CanRenameSelection());
    canvas.ClearSelection();
    CHECK(!canvas.CanRenameSelection());

    canvas.SetSelection(alpha);
    name.model->readOnly = true;
    CHECK(!canvas.CanRenameSelection() && !canvas.RenameNode(NamedAlpha) && name.IsClosed());
}

// 노드 메뉴의 Rename이다. 고칠 이름이 없거나 읽기 전용이면 항목이 없다.
TEST(GraphView_NodeRenameFromTheMenu) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(name.RightClick(name.TitleOf(NamedBeta)));
    ui::MenuRow* rename = name.MenuRow("Rename");
    REQUIRE(rename != nullptr);
    rename->Invoke();
    REQUIRE(name.bench.Paint());
    REQUIRE(canvas.RenamingNode() == NamedBeta && canvas.NodeRenameBox() != nullptr);
    CHECK(canvas.NodeRenameBox()->Editor().IsFocused());
    REQUIRE(name.Press(input::Key::Escape));

    REQUIRE(name.RightClick(name.TitleOf(NameUserOfAlpha)));
    CHECK(name.MenuRow("Delete") != nullptr && name.MenuRow("Rename") == nullptr);
    canvas.CloseContextMenu();

    const Guid both[] = {NamedAlpha, NamedBeta};
    canvas.SetSelection(both);
    REQUIRE(name.RightClick(name.TitleOf(NamedBeta)));
    CHECK(name.MenuRow("Delete") != nullptr && name.MenuRow("Rename") == nullptr);
    canvas.CloseContextMenu();

    name.model->readOnly = true;
    REQUIRE(name.Select(NamedBeta) && name.RightClick(name.TitleOf(NamedBeta)));
    CHECK(canvas.OpenedContextMenu() != nullptr && name.MenuRow("Rename") == nullptr);
}

// 혼자 고른 노드의 제목 글자를 다시 누르면 조금 뒤 열린다.
TEST(GraphView_NodeRenameByASlowSecondClick) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    const Vec2 title = name.TitleOf(NamedAlpha);
    // 고르는 누름은 열지 않는다.
    REQUIRE(name.Click(title));
    CHECK(name.OnlySelected() == NamedAlpha && name.CanvasFocused());
    REQUIRE(name.Wait(RenameWait * 2));
    CHECK(name.IsClosed());

    REQUIRE(name.Click(title));
    REQUIRE(name.Wait(PartOfWait));
    CHECK(name.IsClosed());
    REQUIRE(name.Wait(RenameWait));
    CHECK(canvas.RenamingNode() == NamedAlpha);
    REQUIRE(name.Press(input::Key::Escape));

    // 한 번 열면 다시 저절로 열리지 않는다.
    REQUIRE(name.Wait(RenameWait * 2));
    CHECK(name.IsClosed());
}

TEST(GraphView_NodeRenameSecondClickIsCancelled) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    const Vec2 title = name.TitleOf(NamedAlpha);
    const auto stays = [&name]() noexcept { return name.Wait(RenameWait * 2) && name.IsClosed(); };
    uint32 opened = 0;
    canvas.SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
        [&opened](Guid) noexcept { ++opened; }));

    // 두 번 누르기다.
    REQUIRE(name.Select(NamedAlpha) && name.Click(title) && name.Wait(PartOfWait));
    REQUIRE(name.Click(title, 2));
    CHECK(opened == 1u && stays());

    // 끌기다. 옮긴 뒤 제목을 다시 구한다.
    REQUIRE(name.Down(title));
    REQUIRE(name.bench.Pointer(PointerEventType::Move, title + PastDragThreshold,
                               input::MouseButton::Left));
    REQUIRE(name.Up(title + PastDragThreshold));
    CHECK(stays());
    const Vec2 moved = name.TitleOf(NamedAlpha);
    // 옮긴 자리에서도 다시 누르면 열린다(아래 확인이 제목을 누르고 있다는 대조다).
    REQUIRE(name.Click(moved) && name.Wait(RenameWait * 2));
    CHECK(canvas.RenamingNode() == NamedAlpha);
    REQUIRE(name.Press(input::Key::Escape));

    // 누르고 있는 동안에는 열지 않는다.
    REQUIRE(name.Down(moved) && name.Wait(RenameWait * 2) && name.Up(moved));
    CHECK(stays());

    // 키, 오른쪽 누름, 선택 변경, 초점 이동이다.
    REQUIRE(name.Click(moved) && name.Press(input::Key::Home));
    CHECK(stays());
    canvas.SetView(GraphViewTransform{});
    REQUIRE(name.bench.Paint());
    REQUIRE(name.Click(moved) && name.RightClick(EmptySpot));
    canvas.CloseActionMenu();
    CHECK(stays());
    REQUIRE(name.Select(NamedAlpha) && name.Click(moved));
    const Guid beta[] = {NamedBeta};
    canvas.SetSelection(beta);
    CHECK(stays());
    REQUIRE(name.Select(NamedAlpha) && name.Click(moved));
    REQUIRE(name.DropFocus());
    CHECK(stays());

    // 수식키, 제목 밖, 초점이 없던 누름, 이름이 없는 노드다.
    REQUIRE(name.Select(NamedAlpha) && name.Hold(input::Key::LeftShift, true));
    REQUIRE(name.Click(moved) && name.Hold(input::Key::LeftShift, false));
    CHECK(stays());
    const editor::GraphNodeElement* element = canvas.FindNodeElement(NamedAlpha);
    REQUIRE(element != nullptr);
    const Vec2 body = canvas.View().GraphToPanel(
        element->GraphPosition() +
        Vec2{element->Layout().size.x / 4, element->Layout().title.max.y + BelowTitle});
    REQUIRE(name.Select(NamedAlpha) && name.Click(body));
    CHECK(name.OnlySelected() == NamedAlpha && stays());
    REQUIRE(name.DropFocus());
    REQUIRE(name.Click(moved));
    CHECK(name.OnlySelected() == NamedAlpha && stays());
    REQUIRE(name.Select(NameUserOfAlpha) && name.Click(name.TitleOf(NameUserOfAlpha)));
    CHECK(stays());
}

// 고치는 도중에 바뀌는 것이다.
TEST(GraphView_NodeRenameInterrupted) {
    NameBench name;
    REQUIRE(name.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    GraphCanvas& canvas = name.Canvas();

    // 다른 이름을 고치기 시작하면 앞의 것은 초점을 잃은 때와 같다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("One"));
    REQUIRE(canvas.RenameNode(NamedBeta) && name.bench.Paint());
    CHECK(canvas.RenamingNode() == NamedBeta && name.NameIs(NamedAlpha, "One"));
    REQUIRE(canvas.NodeRenameBox() != nullptr);
    CHECK(canvas.NodeRenameBox()->Editor().SelectedText() == "Beta");
    REQUIRE(name.Type("Two"));
    REQUIRE(canvas.RenameComment(SampleComment) && name.bench.Paint());
    CHECK(name.IsClosed() && name.NameIs(NamedBeta, "Two"));
    CHECK(canvas.RenamingComment() == SampleComment);
    REQUIRE(canvas.RenameNode(NamedBeta) && name.bench.Paint());
    CHECK(canvas.RenamingComment() == Guid{} && canvas.RenamingNode() == NamedBeta);

    // 그래프를 바꾸면 바른 이름은 들어간다.
    REQUIRE(name.Type("Three"));
    REQUIRE(canvas.SetGraph(NamedAlphaGraph) && name.bench.Paint());
    CHECK(name.IsClosed() && name.NameIs(NamedBeta, "Three"));
    REQUIRE(canvas.SetGraph(SampleMain) && name.bench.Paint());

    // 노드가 사라지면 버린다.
    REQUIRE(canvas.RenameNode(NamedBeta) && name.bench.Paint() && name.Type("Lost"));
    GraphCommandList list(name.bench.env.allocator);
    const Guid beta[] = {NamedBeta};
    REQUIRE(list.RemoveNodes(SampleMain, beta));
    REQUIRE(name.bench.model->Execute(list, Invariant("Remove")).IsSuccess());
    CHECK(name.IsClosed() && name.CanvasFocused());
    REQUIRE(name.bench.Paint());

    // 거부하면 그대로다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("Four"));
    name.model->refuseExecutes = true;
    REQUIRE(name.Press(input::Key::Enter));
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "One"));
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas could not rename node {Node} ({Error}, "
                                        "issue {Issue})") == 1);
    name.model->refuseExecutes = false;

    // 모델을 바꾸면 옛 모델에 들어가고, 닫히면 버린다.
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("Five"));
    REQUIRE(canvas.SetModel({}) && name.bench.Paint());
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "Five"));
    CHECK(!canvas.CanRenameNode(NamedAlpha) && !canvas.RenameNode(NamedAlpha));
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(name.model)) && name.bench.Paint());
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint() && name.Type("Six"));
    name.model->Close();
    CHECK(name.IsClosed());
    REQUIRE(name.bench.Paint());
    CHECK(name.NameIs(NamedAlpha, "Five"));
}

// 메뉴와 팔레트로 만든 노드는 바로 이름을 고친다. 만들기와 이름은 undo 둘이다.
TEST(GraphView_NodeRenameAfterPlacing) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(name.RightClick(EmptySpot));
    editor::GraphActionMenu* menu = canvas.OpenedActionMenu();
    REQUIRE(menu != nullptr);
    bool chosen = false;
    for (usize index = 0; !chosen && index < menu->EntryCount(); ++index) {
        if (menu->EntryAt(index).displayName == "Named") {
            chosen = true;
            REQUIRE(menu->ChooseEntry(index));
            break;
        }
    }

    REQUIRE(chosen && name.bench.Paint());
    const Guid made = name.OnlySelected();
    REQUIRE(canvas.RenamingNode() == made && canvas.NodeRenameBox() != nullptr);
    CHECK(canvas.NodeRenameBox()->Editor().IsFocused());
    CHECK(canvas.NodeRenameBox()->Editor().SelectedText() == "New");
    REQUIRE(name.Type("Fresh") && name.Press(input::Key::Enter));
    CHECK(name.NameIs(made, "Fresh"));
    REQUIRE(name.model->Undo().IsSuccess() && name.bench.Paint());
    CHECK(name.NameIs(made, "New"));
    REQUIRE(name.model->Undo().IsSuccess() && name.bench.Paint());
    CHECK(canvas.FindNodeElement(made) == nullptr && !name.model->CanUndo());

    // 팔레트에서 놓아도 초점은 이름 칸에 있다.
    Allocator& allocator = name.bench.env.allocator;
    auto palette = SharedPtr<editor::GraphPalette>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(name.bench.shaper));
    const GraphActionEntry entries[] = {name.NamedEntry()};
    REQUIRE(palette && palette.Value()->Initialize() && palette.Value()->SetEntries(entries));
    auto drag = palette.Value()->MakeDrag(0);
    REQUIRE(drag);
    const ui::DragEvent drop{
        .pointer = {PointerEventType::Move, EmptySpot}, .modifiers = {}, .operation = drag.Value()};
    CHECK(canvas.OnDragOver(drop) == ui::DragOverReply::Accept);
    REQUIRE(canvas.OnDrop(drop) && name.bench.Paint());
    REQUIRE(canvas.RenamingNode() == name.OnlySelected() && canvas.NodeRenameBox() != nullptr);
    CHECK(canvas.NodeRenameBox()->Editor().IsFocused());
    REQUIRE(name.Press(input::Key::Escape));
    CHECK(name.CanvasFocused());

    // 복제에서는 열지 않는다.
    RegistryOptions registryNames;
    registryNames.names = &name.bench.env.names;
    TypeRegistry types(allocator);
    ObjectRegistry objects(allocator, types, RenameObjectContext, registryNames);
    GraphTextContext text(allocator, name.bench.env.names, objects, objects.OwnerAccess());
    canvas.SetClipboard({.text = &text,
                         .sourceAsset = {},
                         .platform = ui::Platform{.writeClipboardText = &AcceptClipboardText}});
    REQUIRE(canvas.CanDuplicateSelection());
    CHECK(canvas.DuplicateSelection() && name.IsClosed());
    canvas.SetClipboard({});
}

// 글자를 조합하는 중에 칸이 닫히면 그 글자도 이름에 들어간다.
TEST(GraphView_NodeRenameKeepsTheComposedText) {
    NameBench name;
    REQUIRE(name.ok && name.UseTextInput());
    GraphCanvas& canvas = name.Canvas();
    const auto compose = [&name, &canvas](Guid node) noexcept {
        return canvas.RenameNode(node) && name.bench.Paint() &&
               name.Compose(canvas.NodeRenameBox());
    };

    // 캔버스를 누름이다.
    REQUIRE(compose(NamedAlpha) && name.Click(EmptySpot));
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "xyz"));
    CHECK(name.textInput->cancels == 0u);
    REQUIRE(name.model->Undo().IsSuccess() && name.bench.Paint());
    CHECK(name.NameIs(NamedAlpha, "Alpha") && !name.model->CanUndo());

    // 다른 이름 고치기와 그래프 바꾸기다.
    REQUIRE(compose(NamedAlpha) && canvas.RenameNode(NamedBeta));
    CHECK(name.NameIs(NamedAlpha, "xyz"));
    REQUIRE(name.Press(input::Key::Escape) && name.model->Undo().IsSuccess() && name.bench.Paint());
    REQUIRE(compose(NamedAlpha) && canvas.SetGraph(NamedAlphaGraph) && name.bench.Paint());
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "xyz"));
    REQUIRE(canvas.SetGraph(SampleMain) && name.model->Undo().IsSuccess() && name.bench.Paint());

    // 조합하는 동안의 Esc는 IME의 것이다. 조합이 끝난 뒤의 Esc가 친 글을 모두 버린다.
    REQUIRE(compose(NamedBeta) && name.Press(input::Key::Escape));
    REQUIRE(canvas.RenamingNode() == NamedBeta && canvas.NodeRenameBox() != nullptr);
    canvas.NodeRenameBox()->Editor().EndComposition();
    CHECK(canvas.NodeRenameBox()->Editor().GetText() == "xyz");
    REQUIRE(name.Press(input::Key::Escape));
    CHECK(name.IsClosed() && name.NameIs(NamedBeta, "Beta"));

    // 모델 바꾸기다.
    REQUIRE(compose(NamedBeta) && canvas.SetModel({}));
    CHECK(name.IsClosed() && name.NameIs(NamedBeta, "xyz"));
}

// 손대지 않은 칸은 그 사이에 다른 곳에서 바꾼 이름을 되돌리지 않는다.
TEST(GraphView_NodeRenameLeavesAnUntouchedName) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint());
    GraphCommandList list(name.bench.env.allocator);
    {
        auto read = name.model->Read();
        REQUIRE(read);
        const auto check = BuildGraphNodeRename(read.Value().View(), SampleMain, NamedAlpha,
                                                "Gamma", name.bench.env.allocator, list);
        REQUIRE(check && check.Value().IsValid());
    }

    REQUIRE(name.bench.model->Execute(list, Invariant("Rename")).IsSuccess());
    REQUIRE(name.bench.Paint() && canvas.RenamingNode() == NamedAlpha);
    REQUIRE(name.Click(EmptySpot));
    CHECK(name.IsClosed() && name.NameIs(NamedAlpha, "Gamma"));
}

// 키를 누른 채 클릭해 만들면 그 키의 글자는 이름에 들어가지 않는다.
TEST(GraphView_NodeRenameSkipsThePlacingKey) {
    NameBench name;
    REQUIRE(name.ok);
    REQUIRE(name.UseTextInput());
    GraphCanvas& canvas = name.Canvas();
    canvas.SetNodeKeySource(
        GraphCanvas::NodeKeySource::CreateLambda([&name](const ui::KeyChord& chord) noexcept {
            return chord == ui::KeyChord{.key = input::Key::N}
                       ? Optional<GraphActionEntry>(name.NamedEntry())
                       : Optional<GraphActionEntry>();
        }));
    REQUIRE(name.FocusCanvas() && name.Hold(input::Key::N, true));
    REQUIRE(name.Click(EmptySpot));
    REQUIRE(canvas.NodeRenameBox() != nullptr);
    REQUIRE(name.Type("nn"));
    CHECK(canvas.NodeRenameBox()->Editor().GetText() == "New");
    // 누르고 있는 키가 한글로 조합되지도 않는다.
    CHECK(!canvas.NodeRenameBox()->Editor().AllowsInputMethod());
    REQUIRE(name.Hold(input::Key::N, false) && name.Type("nn"));
    CHECK(canvas.NodeRenameBox()->Editor().GetText() == "nn");
    CHECK(canvas.NodeRenameBox()->Editor().AllowsInputMethod());
    const Guid made = canvas.RenamingNode();
    REQUIRE(name.Press(input::Key::Enter));
    CHECK(name.NameIs(made, "nn"));
}

// 칸은 제목 글자를 덮는다. 축소해도 읽을 수 있고, 제목이 보기 밖이어도 화면 안에 있다.
TEST(GraphView_NodeRenameBoxPlace) {
    NameBench name;
    REQUIRE(name.ok);
    GraphCanvas& canvas = name.Canvas();
    REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint());
    REQUIRE(canvas.NodeRenameBox() != nullptr);
    const auto over = canvas.NodeRenameBox()->GetGeometry().WindowBounds();
    REQUIRE(over);
    CHECK(over.Value().Contains(name.TitleOf(NamedAlpha)));
    REQUIRE(name.Press(input::Key::Escape));

    GraphViewTransform far;
    REQUIRE(far.ZoomAbout({0, 0}, -8, false));
    GraphViewTransform left;
    left.viewOffset = {2000, 2000};
    GraphViewTransform right;
    right.viewOffset = {-2000, -2000};
    for (const GraphViewTransform& view : {far, left, right}) {
        canvas.SetView(view);
        REQUIRE(name.bench.Paint());
        REQUIRE(canvas.RenameNode(NamedAlpha) && name.bench.Paint());
        const ui::EditableTextBox* box = canvas.NodeRenameBox();
        REQUIRE(box != nullptr);
        CHECK(box->GetGeometry().render.m00 * box->Editor().FontSize() > 11.9f);
        const auto bounds = box->GetGeometry().WindowBounds();
        REQUIRE(bounds);
        CHECK(bounds.Value().min.x >= 0 && bounds.Value().min.y >= 0);
        CHECK(bounds.Value().max.x <= CanvasViewport.x + 0.5f &&
              bounds.Value().max.y <= CanvasViewport.y + 0.5f);
        REQUIRE(name.Press(input::Key::Escape));
    }
}

// 이동 줄의 조각은 주인 노드의 제목이라 새 이름을 따른다.
TEST(GraphView_NodeRenameMovesTheTrail) {
    NameBench name;
    REQUIRE(name.ok);
    Allocator& allocator = name.bench.env.allocator;
    editor::GraphNavigator navigator(allocator);
    REQUIRE(navigator.Start(name.bench.canvas));
    auto bar = SharedPtr<editor::GraphTitleBar>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(name.bench.shaper));
    REQUIRE(bar && bar.Value()->Initialize());
    bar.Value()->SetNavigator(&navigator);
    REQUIRE(navigator.Open(NamedAlphaGraph));
    bar.Value()->Update();
    REQUIRE(bar.Value()->Trail()->CrumbCount() == 2u);
    CHECK(bar.Value()->Trail()->CrumbText(1) == "Alpha");

    GraphCommandList list(allocator);
    {
        auto read = name.model->Read();
        REQUIRE(read);
        const auto check = BuildGraphNodeRename(read.Value().View(), SampleMain, NamedAlpha,
                                                "Gamma", allocator, list);
        REQUIRE(check && check.Value().IsValid());
    }

    REQUIRE(name.model->Execute(list, Invariant("Rename")).IsSuccess());
    bar.Value()->Update();
    CHECK(bar.Value()->Trail()->CrumbText(1) == "Gamma");
    bar.Value()->SetNavigator(nullptr);
    navigator.Stop();
}

} // namespace graph_node_rename_tests_file
