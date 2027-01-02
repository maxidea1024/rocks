#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/DragDrop/OutlinerDragOperation.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Outliner Actor 폴더 self-test다(Docs/Design/RocksStrata 46.7절 — self-test 프로젝트의 레벨 흐름
// 안): 도구 줄 단추를 실제로 눌러 고른 Actor를 넣은 폴더를 만들면 이름 편집이 열리고, 문맥 메뉴의
// Create Subfolder·Move To·Select가 있으며, 행 끌기로 넣고 빼고, 현재 폴더에 새 Actor가 들어가고,
// 빈 폴더를 감추며, 지우면 안의 것이 남고, 되돌리면 처음으로 돌아온다.
namespace rocks::editor {

namespace {

// 캡처 파일 이름이다(직접 화면 확인): 이름 편집이 열린 새 폴더, 폴더 문맥 메뉴, 폴더 두 겹이다.
constexpr StringView FolderSelfTestRenameCapture = "OutlinerFolderRename.ppm";
constexpr StringView FolderSelfTestMenuCapture = "OutlinerFolderMenu.ppm";
constexpr StringView FolderSelfTestMoveCapture = "OutlinerFolderMoveTo.ppm";
constexpr StringView FolderSelfTestTreeCapture = "OutlinerFolders.ppm";
// 현재 폴더 표시와 설정 메뉴다(46.6절).
constexpr StringView FolderSelfTestCurrentCapture = "OutlinerFolderCurrent.ppm";
constexpr StringView FolderSelfTestSettingsCapture = "OutlinerSettingsMenu.ppm";
// 새 폴더의 첫 이름이다(ActorFolders::DefaultName에 번호).
constexpr StringView FolderSelfTestFirstName = "NewFolder1";
constexpr StringView FolderSelfTestName = "Props";
// 폴더 이름에 쓸 수 없는 글자가 든 이름이다.
constexpr StringView FolderSelfTestBadName = "Props/Small";
// 문맥 메뉴 항목 글이다(원문).
constexpr StringView FolderSelfTestCreateRow = "Create Folder";
constexpr StringView FolderSelfTestSubfolderRow = "Create Subfolder";
constexpr StringView FolderSelfTestDuplicateHierarchyRow = "Duplicate Hierarchy";
constexpr StringView FolderSelfTestSelectRow = "Select";
constexpr StringView FolderSelfTestMoveToRow = "Move To";
constexpr StringView FolderSelfTestMakeCurrentRow = "Make Current Folder";
constexpr StringView FolderSelfTestClearCurrentRow = "Clear Current Folder";
constexpr StringView FolderSelfTestHideEmptyRow = "Hide Empty Folders";
// 이름 편집이 열리기까지 그리는 프레임 묶음 상한이다(다시 만들기 → 배치 → 편집).
constexpr uint32 FolderSelfTestFrameSets = 4;

// root 아래에서 글이 label인 메뉴 행을 찾는다(깊이 우선 — 없으면 null).
ui::MenuRow* FindFolderSelfTestRow(ui::Element* root, StringView label) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuRow* found = FindFolderSelfTestRow(root->ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool OutlinerView::CheckFolders(ObjectHandle parent, ObjectHandle child,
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
    if (!expect(document != nullptr && world != nullptr &&
                    model_.FindByActor(parent) != OutlinerNoItem &&
                    model_.Folders().Folders().IsEmpty(),
                "the self-test level has no folders before the folder checks")) {
        return false;
    }

    ui::Application* application = ui::Application::Find(*this);
    if (application == nullptr || !context.capture.IsBound() || !context.drawFrames.IsBound()) {
        Log::Info(LogLevelEditor,
                  "Shell self-test skipped the Outliner folder checks: no application or capture");
        return true;
    }

    const usize undoBefore = document->History().UndoCount();
    const auto keyOf = [this](ObjectHandle actor) noexcept {
        const uint32 index = model_.FindByActor(actor);
        return index != OutlinerNoItem ? model_.Item(index).key : uint64{0};
    };
    const auto parentOf = [this](uint32 index) noexcept {
        return index != OutlinerNoItem ? model_.Item(index).parent : OutlinerNoItem;
    };
    // 골라진 폴더 하나다(없으면 OutlinerNoItem).
    const auto selected = [this]() noexcept {
        FlushRebuild();
        return OnlySelectedFolder();
    };
    // 새 폴더 행의 이름 편집이 열릴 때까지 프레임을 그린다.
    const auto waitRename = [this, &context]() noexcept {
        for (uint32 set = 0; set < FolderSelfTestFrameSets; ++set) {
            const uint32 folder = OnlySelectedFolder();
            const OutlinerRow* row =
                folder != OutlinerNoItem ? RowFor(model_.Item(folder).key) : nullptr;
            if (row != nullptr && row->Label()->IsInEditMode()) {
                return true;
            }

            if (!context.drawFrames.Execute()) {
                return false;
            }
        }

        return false;
    };
    const auto cancelRename = [this]() noexcept {
        const uint32 folder = OnlySelectedFolder();
        OutlinerRow* row = folder != OutlinerNoItem ? RowFor(model_.Item(folder).key) : nullptr;
        if (row != nullptr) {
            row->Label()->CancelEditMode();
        }
    };

    // 도구 줄 단추 → 고른 부모가 든 폴더(자식은 부착으로 따라간다).
    const ObjectHandle parentOnly[] = {parent};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), parentOnly),
                        "select the self-test parent");
    FlushRebuild();
    expect(context.drawFrames.Execute(), "the Outliner is laid out before the folder checks");
    const auto button = createFolder_->GetGeometry().WindowBounds();
    const usize undoBeforeCreate = document->History().UndoCount();
    expect(button &&
               application->RoutePointer(
                   {.type = ui::PointerEventType::Down, .position = button.Value().Center()}) &&
               application->RoutePointer(
                   {.type = ui::PointerEventType::Up, .position = button.Value().Center()}),
           "the Create Folder button takes a click");
    const uint32 created = selected();
    if (!expect(created != OutlinerNoItem && model_.Folders().Folders().Size() == 1 &&
                    model_.Item(created).label.View() == FolderSelfTestFirstName &&
                    parentOf(model_.FindByActor(parent)) == created &&
                    parentOf(model_.FindByActor(child)) == model_.FindByActor(parent) &&
                    document->Selection().Count() == 0 &&
                    document->History().UndoCount() == undoBeforeCreate + 1,
                "Create Folder puts the selected actor in a new selected folder in one step")) {
        return false;
    }

    const Guid props = model_.Item(created).folder;
    const uint64 propsKey = model_.Item(created).key;
    expect(waitRename(), "the new folder opens its name for editing");
    expect(context.capture.Execute(FolderSelfTestRenameCapture), "the new folder is captured");
    Text error;
    expect(!ValidateName(propsKey, FolderSelfTestBadName, error) && !error.IsEmpty(),
           "a folder name with a slash is refused with a reason");
    cancelRename();
    CommitRename(propsKey, FolderSelfTestName, ui::TextCommitReason::Enter);
    FlushRebuild();
    const uint32 renamed = model_.FindByFolder(props);
    expect(renamed != OutlinerNoItem && model_.Item(renamed).key == propsKey &&
               model_.Item(renamed).label.View() == FolderSelfTestName &&
               tree_->IsSelected(propsKey) && OnlySelectedFolder() == renamed,
           "renaming keeps the folder row selected");

    // 문맥 메뉴: 폴더 하나면 다섯 항목이 있다. Move To를 펼친 화면도 남긴다.
    const bool menuOpened =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk();
    ui::Element* content = menuOpened ? contextMenu_->MenuContent() : nullptr;
    ui::MenuRow* subfolderRow = FindFolderSelfTestRow(content, FolderSelfTestSubfolderRow);
    ui::MenuRow* moveRow = FindFolderSelfTestRow(content, FolderSelfTestMoveToRow);
    const ui::MenuRow* selectRow = FindFolderSelfTestRow(content, FolderSelfTestSelectRow);
    expect(FindFolderSelfTestRow(content, FolderSelfTestCreateRow) != nullptr &&
               subfolderRow != nullptr &&
               FindFolderSelfTestRow(content, FolderSelfTestDuplicateHierarchyRow) != nullptr &&
               selectRow != nullptr && selectRow->HasSubMenu() && moveRow != nullptr &&
               moveRow->HasSubMenu() &&
               FindFolderSelfTestRow(content, FolderSelfTestMakeCurrentRow) != nullptr &&
               FindFolderSelfTestRow(content, FolderSelfTestClearCurrentRow) != nullptr,
           "the folder menu has Create Folder, Create Subfolder, Duplicate Hierarchy, Select, Move "
           "To and the current folder entries");
    if (menuOpened) {
        expect(context.capture.Execute(FolderSelfTestMenuCapture), "the folder menu is captured");
    }

    if (moveRow != nullptr) {
        expect(moveRow->OpenSubMenuFocused(0).IsOk() &&
                   context.capture.Execute(FolderSelfTestMoveCapture),
               "the Move To menu opens and is captured");
    }

    if (subfolderRow != nullptr) {
        subfolderRow->Invoke();
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    const uint32 inner = selected();
    if (!expect(inner != OutlinerNoItem && model_.Item(inner).folder != props &&
                    parentOf(inner) == model_.FindByFolder(props),
                "Create Subfolder makes a selected folder inside the folder")) {
        return false;
    }

    const Guid subfolder = model_.Item(inner).folder;
    expect(waitRename(), "the new subfolder opens its name for editing");
    cancelRename();

    // 붙은 자식을 하위 폴더로 끈다: 떨어져 폴더에 들고 고른 채로 보인다.
    const ui::PointerReply childDrag = BeginRowDrag(keyOf(child), ui::PointerEvent{});
    if (expect(static_cast<bool>(childDrag.beginDrag), "dragging the child row starts")) {
        ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = childDrag.beginDrag};
        const uint64 innerKey = model_.Item(model_.FindByFolder(subfolder)).key;
        expect(DragOverRow(innerKey, event) == ui::DragOverReply::Accept &&
                   DropOnRow(innerKey, event),
               "the subfolder takes the attached child");
        FlushRebuild();
        const uint32 moved = model_.FindByActor(child);
        expect(AttachParentActor(*world, child).IsNull() &&
                   parentOf(moved) == model_.FindByFolder(subfolder) &&
                   tree_->IsSelected(keyOf(child)) && document->Selection().Contains(child),
               "dropping on a folder detaches the actor into it and keeps it selected");
        expect(DragOverRow(innerKey, event) == ui::DragOverReply::Reject,
               "the folder refuses an actor it already holds");
        LeaveDropTarget(event);
    }

    expect(context.capture.Execute(FolderSelfTestTreeCapture), "the folder tree is captured");
    expect(CheckFolderDuplicate(props, subfolder, parent, child, context),
           "the Outliner duplicates folders with their contents");

    // 폴더를 끈다: 자기 안·Actor는 거부, World 줄은 맨 위로 옮긴다.
    const ui::PointerReply outerDrag = BeginRowDrag(propsKey, ui::PointerEvent{});
    const ui::PointerReply innerDrag =
        BeginRowDrag(model_.Item(model_.FindByFolder(subfolder)).key, ui::PointerEvent{});
    if (expect(outerDrag.beginDrag && innerDrag.beginDrag, "dragging the folder rows starts")) {
        ui::DragEvent outer{.pointer = {}, .modifiers = {}, .operation = outerDrag.beginDrag};
        expect(DragOverRow(model_.Item(model_.FindByFolder(subfolder)).key, outer) ==
                       ui::DragOverReply::Reject &&
                   DragOverRow(keyOf(parent), outer) == ui::DragOverReply::Reject &&
                   DragOverRow(OutlinerWorldItemKey, outer) == ui::DragOverReply::Reject,
               "a folder is refused inside itself, on an actor and where it already is");
        LeaveDropTarget(outer);
        ui::DragEvent inside{.pointer = {}, .modifiers = {}, .operation = innerDrag.beginDrag};
        expect(DropOnRow(OutlinerWorldItemKey, inside), "the World row takes the subfolder");
        FlushRebuild();
        expect(parentOf(model_.FindByFolder(subfolder)) == OutlinerNoItem &&
                   parentOf(model_.FindByActor(child)) == model_.FindByFolder(subfolder),
               "the moved folder keeps its actor");
        LeaveDropTarget(inside);
    }

    // 현재 폴더: 행이 "(Current)"를 보이고 새 Actor가 그 폴더에 들어간다.
    SelectOnlyRow(propsKey);
    // 낮은 Outliner에서는 폴더 행이 보이는 범위 밖이라 행 요소가 없다. 보이는 데로 옮긴 뒤 본다.
    RevealKey(propsKey);
    // 밀린 다시 채우기 없이도(가만히 있는 Outliner) 표시가 바뀌는지 본다.
    expect(context.drawFrames.Execute(), "the Outliner is idle before the current folder checks");
    expect(RowFor(propsKey) != nullptr, "the folder row is shown before the current folder checks");
    const auto isMarked = [this, propsKey]() noexcept {
        const OutlinerRow* row = RowFor(propsKey);
        return row != nullptr && row->CurrentMark()->GetVisibility() == ui::Visibility::Visible;
    };
    SetCurrentFolder(props);
    expect(isMarked(), "the current folder row is marked");
    expect(context.drawFrames.Execute(), "the Outliner draws the current folder row");
    // 이름이 먼저 자리를 갖는다: 좁은 칸에서도 "(Current)"가 짧은 폴더 이름을 가리지 않는다.
    const OutlinerRow* currentRow = RowFor(propsKey);
    expect(currentRow != nullptr && currentRow->Label()->GetGeometry().size.x + 0.5f >=
                                        currentRow->Label()->GetDesiredSize().x,
           "the current folder mark leaves room for the folder name");
    SetCurrentFolder(Guid{});
    expect(RowFor(propsKey) != nullptr && !isMarked() && !IsCurrentFolder(props),
           "clearing the current folder removes the mark");
    Step(true);
    expect(isMarked() && IsCurrentFolder(props), "undo marks the current folder again");
    expect(context.capture.Execute(FolderSelfTestCurrentCapture), "the current folder is captured");
    // 고른 폴더는 부모를 접었다 펼쳐도 고른 채다(46.5절).
    WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, false), "collapse the World row");
    expect(context.drawFrames.Execute(), "the Outliner draws the collapsed World row");
    WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, true), "expand the World row");
    expect(tree_->IsSelected(propsKey), "collapsing and expanding keeps the folder selected");
    const CommandResult placed = OutlinerActions::PlaceActor(
        Target(), document->Revision(), ObjectTypeIdOf<Actor>(), "Actor", Vec3d{}, false);
    FlushRebuild();
    expect(placed.IsSuccess() &&
               parentOf(model_.FindByActor(placed.created)) == model_.FindByFolder(props),
           "a placed actor goes into the current folder");

    // 설정 메뉴와 빈 폴더 감추기다(저장한 값은 처음 값으로 되돌린다).
    const bool hidBefore = preferences_.Values().hideEmptyFolders;
    const bool settingsOpened = settings_->OpenFocused(0, ui::FocusCause::Pointer).IsOk();
    expect(settingsOpened &&
               FindFolderSelfTestRow(settings_->MenuContent(), FolderSelfTestHideEmptyRow) !=
                   nullptr &&
               context.capture.Execute(FolderSelfTestSettingsCapture),
           "the Outliner settings menu opens and is captured");
    settings_->Close();
    Guid emptyFolder;
    expect(OutlinerFolderActions::CreateInside(Target(), document->Revision(), Guid{}, emptyFolder)
               .IsSuccess(),
           "an empty folder is made");
    SetHideEmptyFolders(true);
    const uint32 hiddenFolder = model_.FindByFolder(emptyFolder);
    expect(hiddenFolder != OutlinerNoItem && !model_.Item(hiddenFolder).included &&
               model_.Item(model_.FindByFolder(props)).included,
           "Hide Empty Folders hides only the folders without actors");
    SetHideEmptyFolders(false);
    expect(model_.Item(model_.FindByFolder(emptyFolder)).included,
           "turning Hide Empty Folders off shows the empty folder again");
    SetHideEmptyFolders(hidBefore);

    // 폴더를 지워도 안의 Actor는 남아 맨 위로 올라온다.
    SelectOnlyRow(propsKey);
    DeleteSelection();
    FlushRebuild();
    expect(model_.FindByFolder(props) == OutlinerNoItem &&
               model_.FindByActor(parent) != OutlinerNoItem &&
               parentOf(model_.FindByActor(parent)) == OutlinerNoItem,
           "deleting a folder keeps its actor at the root");

    // 모두 되돌리면 폴더가 없고 자식이 다시 붙는다.
    while (document->History().UndoCount() > undoBefore && CanStep(true)) {
        Step(true);
    }

    FlushRebuild();
    expect(document->History().UndoCount() == undoBefore && model_.Folders().Folders().IsEmpty() &&
               AttachParentActor(*world, child) == parent &&
               parentOf(model_.FindByActor(child)) == model_.FindByActor(parent),
           "undo removes the folders and attaches the child again");
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), true), "expand the self-test parent");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    return passed;
}

} // namespace rocks::editor
