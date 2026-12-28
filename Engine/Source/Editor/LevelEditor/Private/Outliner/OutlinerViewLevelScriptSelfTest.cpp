#include "OutlinerView.h"

#include "OutlinerDragOperation.h"
#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Input/InputEvent.h>
#include <Localization/Loc.h>
#include <Object/ClassRef.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/LevelScript.generated.h>
#include <World/World.h>

// Outliner 레벨 스크립트 줄 self-test다(Docs/Design/LevelScript 11.10절 — self-test 프로젝트의 레벨
// 흐름 안): 맨 위 줄과 눈 없음, 고르면 문서에서도 골라지고 Rename·Delete가 꺼짐, 끌기와 놓기 거부,
// 실제 Ctrl+A가 스크립트를 빼고 고름, 문맥 메뉴의 Edit Level Script, Remove Level Script와
// undo, 고른 Actor를 스크립트에 넣는 항목을 본다.
namespace rocks::editor {

namespace {

constexpr StringView LevelScriptSelfTestRowCapture = "OutlinerLevelScriptRow.ppm";
constexpr StringView LevelScriptSelfTestMenuCapture = "OutlinerLevelScriptMenu.ppm";
constexpr StringView LevelScriptSelfTestActorCapture = "OutlinerLevelScriptActorMenu.ppm";
constexpr StringView LevelScriptSelfTestEditRow = "Edit Level Script";
constexpr StringView LevelScriptSelfTestRemoveRow = "Remove Level Script";
constexpr StringView LevelScriptSelfTestReferenceRow = "Add Reference to Level Script";
constexpr StringView LevelScriptSelfTestEventRow = "Add Level Script Event";

// root 아래에서 글이 label인 메뉴 행을 찾는다(깊이 우선 — 없으면 null).
ui::MenuRow* FindLevelScriptSelfTestRow(ui::Element* root, StringView label) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuRow* found = FindLevelScriptSelfTestRow(root->ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool OutlinerView::CheckLevelScriptRow(ObjectHandle parent, ObjectHandle child,
                                       const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    const OutlinerEditTarget target = Target();
    if (!expect(document != nullptr && world != nullptr && target.IsValid(),
                "the level script check has an open level")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const ObjectHandle level = world->PersistentLevel();
    CommandHeader header;
    header.document = document->Id();
    const CommandResult made =
        target.structure->SetLevelScript(header, level, ClassRef<LevelScript>::Of<LevelScript>());
    FlushRebuild();
    const uint32 item = model_.FindLevelScript();
    if (!expect(made.IsSuccess() && item != OutlinerNoItem, "the level script gets a row")) {
        return false;
    }

    const uint64 key = model_.Item(item).key;
    const auto index = tree_->FindIndex(key);
    expect(index && index.Value() == 1, "the level script row is the first row under the World");

    // 고르면 문서에서도 골라지고 이름 바꾸기와 지우기가 꺼진다.
    SelectOnlyRow(key);
    expect(document->Selection().Count() == 1 && document->Selection().Contains(made.created) &&
               tree_->SelectedKeys().Size() == 1 && FooterSelected() == 0,
           "selecting the level script row selects the script and counts no actor");
    expect(commands_ && !commands_->IsEnabled(GenericRenameCommand) &&
               !commands_->IsEnabled(GenericDeleteCommand),
           "Rename and Delete are disabled on the level script row");
    expect(!HasRowEye(key), "the level script row has no eye");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(LevelScriptSelfTestRowCapture),
               "the level script row is captured");
    }

    // 끌 수 없고, 그 위에 놓을 수도 없다.
    expect(!BeginRowDrag(key, ui::PointerEvent{}).beginDrag,
           "the level script row can't be dragged");
    auto operation = SharedPtr<OutlinerDragOperation>::TryMake(allocator_, allocator_, shaper_);
    const ObjectHandle dragged[] = {child};
    if (expect(operation && operation.Value()->Initialize(dragged, {}, Invariant("Child")).IsOk(),
               "a level script row drag operation is made")) {
        ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = operation.Value()};
        expect(DragOverRow(key, event) == ui::DragOverReply::Reject,
               "the level script row refuses a dropped actor");
        LeaveDropTarget(event);
    }

    // 문맥 메뉴로 지우고 되돌린다.
    const bool menuOpened =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk();
    ui::MenuRow* remove = FindLevelScriptSelfTestRow(
        menuOpened ? contextMenu_->MenuContent() : nullptr, LevelScriptSelfTestRemoveRow);
    if (menuOpened && context.capture.IsBound()) {
        expect(context.capture.Execute(LevelScriptSelfTestMenuCapture),
               "the level script menu is captured");
    }

    // 편집기를 띄우지 않으려고 누르지는 않는다.
    const ui::MenuRow* edit = FindLevelScriptSelfTestRow(
        menuOpened ? contextMenu_->MenuContent() : nullptr, LevelScriptSelfTestEditRow);
    expect(edit != nullptr && edit->IsEnabled(), "the level script menu has Edit Level Script");
    if (expect(remove != nullptr && remove->IsEnabled(),
               "the level script menu has Remove Level Script")) {
        remove->Invoke();
        FlushRebuild();
        expect(world->GetLevelScript(level).IsNull() &&
                   model_.FindLevelScript() == OutlinerNoItem && document->Selection().Count() == 0,
               "Remove Level Script removes the script and its row");
        Step(true);
        FlushRebuild();
        expect(world->GetLevelScript(level) == made.created && tree_->IsSelected(key),
               "undo brings the level script row back selected");
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    // Actor를 넣는 두 항목은 보이고 꺼져 있다(지금 스크립트는 고칠 원문이 없는 C++ 클래스다).
    const ObjectHandle one[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), one), "select the self-test child");
    FlushRebuild();
    const bool actorMenu =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk();
    ui::Element* const actorRows = actorMenu ? contextMenu_->MenuContent() : nullptr;
    const ui::MenuRow* reference =
        FindLevelScriptSelfTestRow(actorRows, LevelScriptSelfTestReferenceRow);
    const ui::MenuRow* event = FindLevelScriptSelfTestRow(actorRows, LevelScriptSelfTestEventRow);
    expect(reference != nullptr && !reference->IsEnabled() && event != nullptr &&
               event->HasSubMenu() && !event->IsEnabled(),
           "an actor can't be added to a C++ level script");
    if (actorMenu && context.capture.IsBound()) {
        expect(context.capture.Execute(LevelScriptSelfTestActorCapture),
               "the level script items of an actor are captured");
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    // 트리에 초점을 둔 실제 Ctrl+A다.
    ui::Application* application = ui::Application::Find(*this);
    if (application == nullptr) {
        Log::Info(LogLevelEditor,
                  "Shell self-test skipped the level script Ctrl+A check: no application");
    } else {
        const input::InputEvent keys[] = {input::InputEvent::KeyDown(input::Key::LeftControl),
                                          input::InputEvent::KeyDown(input::Key::A),
                                          input::InputEvent::KeyUp(input::Key::A),
                                          input::InputEvent::KeyUp(input::Key::LeftControl)};
        bool routed = application->SetFocus(0, *tree_).IsOk();
        for (const input::InputEvent& event : keys) {
            routed = application->RouteKey(0, event).IsOk() && routed;
        }

        expect(routed && document->Selection().Contains(parent) &&
                   document->Selection().Contains(child) &&
                   !document->Selection().Contains(made.created) && !tree_->IsSelected(key),
               "Ctrl+A in the tree leaves the level script out");
        expect(commands_ && commands_->IsEnabled(GenericDeleteCommand),
               "Delete stays enabled after Ctrl+A");
    }

    // 만들기 전으로 되돌린다.
    while (document->History().UndoCount() > undoBefore) {
        const usize count = document->History().UndoCount();
        Step(true);
        if (document->History().UndoCount() == count) {
            break;
        }
    }

    FlushRebuild();
    expect(world->GetLevelScript(level).IsNull() && document->History().UndoCount() == undoBefore,
           "undo removes the level script of the check");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    return passed;
}

} // namespace rocks::editor
