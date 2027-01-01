#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/OutlinerDragOperation.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/World.h>

// Outliner World 줄 self-test다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 8 —
// self-test 프로젝트의 레벨 흐름 안): 첫 줄·글자·Type·툴팁, 검색 중에도 남음·펼침 되돌림, 고르면
// Actor 선택이 비고 Rename·Delete가 꺼짐, 문맥 메뉴 Hierarchy 두 항목(캡처)과 World Settings 실행,
// 실제 두 번 누르기로 패널 열기, 자식 Actor를 World 줄에 놓으면 떼기(Undo로 되돌림)를 본다.
namespace rocks::editor {

namespace {

// 캡처 파일 이름이다(직접 화면 확인 — 41.4절 8).
constexpr StringView WorldSelfTestMenuCapture = "OutlinerWorldMenu.ppm";
constexpr StringView WorldSelfTestRowCapture = "OutlinerWorldRow.ppm";
// 두 번 누르기 직전(World 줄이 골라진 모양)이다.
constexpr StringView WorldSelfTestSelectedCapture = "OutlinerWorldSelected.ppm";
// 두 번째 누름의 clickCount다(같은 자리 두 번 누르기).
constexpr uint8 WorldSelfTestDoubleClick = 2;
// 어떤 Actor 이름과도 맞지 않는 검색어다.
constexpr StringView WorldSelfTestNoMatch = "NoActorMatchesThisSearch";
// World 줄 Type 열 글이다(OutlinerWorldTypeText 원문).
constexpr StringView WorldSelfTestType = "World";
// World 줄 글자 꼬리다(OutlinerWorldLabelText 원문 "{Level} (Editor)").
constexpr StringView WorldSelfTestLabelSuffix = " (Editor)";
// 문맥 메뉴 Hierarchy 항목 글이다(원문).
constexpr StringView WorldSelfTestBrowseRow = "Browse to Asset";
constexpr StringView WorldSelfTestSettingsRow = "World Settings";
constexpr StringView WorldSelfTestRenameRow = "Rename";

// root 아래에서 글이 label인 메뉴 행을 찾는다(깊이 우선 — 없으면 null).
ui::MenuRow* FindWorldSelfTestRow(ui::Element* root, StringView label) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuRow* found = FindWorldSelfTestRow(root->ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool OutlinerView::CheckWorldRow(ObjectHandle parent, ObjectHandle child,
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
    if (!expect(document != nullptr && world != nullptr && model_.HasWorldItem(),
                "the Outliner has a World row for the open level")) {
        return false;
    }

    // 첫 줄은 World 줄이고 이름은 레벨 이름 + " (Editor)"다(UE GetWorldDescription).
    FlushRebuild();
    String levelName(allocator_);
    LevelName(levelName);
    const auto first = tree_->FindIndex(OutlinerWorldItemKey);
    expect(first && first.Value() == 0 && model_.WorldLabel() == levelName.View() &&
               !levelName.IsEmpty(),
           "the World row is the first row and carries the level name");
    expect(tree_->IsExpanded(OutlinerWorldItemKey), "the World row starts expanded");

    // 캡처가 셸 프레임을 그려 행이 배치된다(행 모양 — 직접 화면 확인).
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(WorldSelfTestRowCapture), "the World row is captured");
    }

    OutlinerRow* row = RowFor(OutlinerWorldItemKey);
    const StringView shown = row != nullptr ? row->WorldLabel()->GetText() : StringView();
    expect(row != nullptr && shown.StartsWith(levelName.View()) &&
               shown.EndsWith(WorldSelfTestLabelSuffix) &&
               shown.ByteCount() ==
                   levelName.View().ByteCount() + WorldSelfTestLabelSuffix.ByteCount() &&
               row->Type()->GetText() == WorldSelfTestType && row->WorldLabel()->HasToolTip() &&
               row->Label()->GetVisibility() == ui::Visibility::Collapsed &&
               row->Icon()->GetVisibility() != ui::Visibility::Collapsed,
           "the World row shows '<Level> (Editor)', the World type, a tool tip and an icon");
    expect(row != nullptr && row->WorldLabel()->GetClipping() == ui::ElementClipping::OnDemand &&
               row->Label()->GetClipping() == ui::ElementClipping::OnDemand &&
               row->Type()->GetClipping() == ui::ElementClipping::OnDemand,
           "the Outliner row cells clip at their column edge");

    // 맞는 것이 없는 검색에도 World 줄이 남고, 지우면 펼침이 돌아온다. 접어 둔 World 줄은 검색
    // 뒤에도 접혀 있다.
    const uint32 parentIndex = model_.FindByActor(parent);
    const uint32 childIndex = model_.FindByActor(child);
    if (!expect(parentIndex != OutlinerNoItem && childIndex != OutlinerNoItem,
                "the self-test parent and child are listed under the World row")) {
        return false;
    }

    const uint64 parentKey = model_.Item(parentIndex).key;
    const uint64 childKey = model_.Item(childIndex).key;
    String childLabel(allocator_);
    expect(childLabel.TryAssign(model_.Item(childIndex).label.View()).IsOk(),
           "the self-test child label is copied");
    ApplyFilter(WorldSelfTestNoMatch);
    expect(tree_->FindIndex(OutlinerWorldItemKey).IsOk() && model_.RootCount() == 0,
           "the World row stays while the search matches no actor");
    ApplyFilter({});
    expect(tree_->IsExpanded(OutlinerWorldItemKey) && tree_->IsExpanded(parentKey) &&
               tree_->FindIndex(childKey).IsOk(),
           "clearing the search restores the World row expansion");
    WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, false), "collapse the World row");
    ApplyFilter(WorldSelfTestNoMatch);
    ApplyFilter({});
    expect(!tree_->IsExpanded(OutlinerWorldItemKey),
           "a collapsed World row stays collapsed after a search");
    WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, true), "expand the World row");

    // World 줄 고르기 → Actor 선택이 빈다(UE CanInteract·OnItemSelectionChanged). Rename·Delete
    // 꺼짐.
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    SelectOnlyRow(OutlinerWorldItemKey);
    expect(document->Selection().Count() == 0 && tree_->IsSelected(OutlinerWorldItemKey) &&
               tree_->SelectedKeys().Size() == 1 && FooterSelected() == 0,
           "selecting the World row clears the actor selection and keeps the row selected");
    expect(commands_ && !commands_->IsEnabled(GenericRenameCommand) &&
               !commands_->IsEnabled(GenericDeleteCommand),
           "Rename and Delete are disabled on the World row");

    // 문맥 메뉴 Hierarchy 묶음: Browse to Asset(저장된 레벨 — 켜짐)·World Settings.
    const bool menuOpened =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk();
    ui::Element* content = menuOpened ? contextMenu_->MenuContent() : nullptr;
    ui::MenuRow* browse = FindWorldSelfTestRow(content, WorldSelfTestBrowseRow);
    ui::MenuRow* settings = FindWorldSelfTestRow(content, WorldSelfTestSettingsRow);
    ui::MenuRow* rename = FindWorldSelfTestRow(content, WorldSelfTestRenameRow);
    expect(browse != nullptr && browse->IsEnabled() && settings != nullptr &&
               settings->IsEnabled() && rename != nullptr && !rename->IsEnabled(),
           "the World row menu has Browse to Asset and World Settings, and Rename is disabled");
    if (menuOpened && context.capture.IsBound()) {
        expect(context.capture.Execute(WorldSelfTestMenuCapture), "the World row menu is captured");
    }

    // World Settings 패널은 Inspector가 등록할 때만 있다(LevelEditor만 올린 셸은 건너뛴다).
    const bool hasPanel =
        context.panels != nullptr && context.panels->IsRegistered(ShellWorldSettingsPanelId);
    const auto closePanel = [this, &context]() noexcept {
        return extensions_ != nullptr &&
               extensions_->ClosePanel(ShellWorldSettingsPanelId).IsOk() &&
               !context.panels->IsOpen(ShellWorldSettingsPanelId);
    };
    if (!hasPanel) {
        Log::Info(LogLevelEditor,
                  "Shell self-test skipped the World Settings panel checks: the panel is not "
                  "registered");
    }

    if (hasPanel && settings != nullptr) {
        expect(!context.panels->IsOpen(ShellWorldSettingsPanelId),
               "the World Settings panel is closed before the World row opens it");
        settings->Invoke();
        expect(context.panels->IsOpen(ShellWorldSettingsPanelId),
               "the World row menu opens the World Settings panel");
        expect(closePanel(), "the World Settings panel closes again");
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    // 실제 두 번 누르기(행 자리 — 캡처가 행을 배치했다) → World Settings(UE HandleDoubleClick).
    ui::Application* application = ui::Application::Find(*this);
    if (hasPanel && (application == nullptr || !context.capture.IsBound())) {
        Log::Info(LogLevelEditor,
                  "Shell self-test skipped the World row double-click: no application or capture");
    }

    if (hasPanel && application != nullptr && context.capture.IsBound()) {
        expect(context.capture.Execute(WorldSelfTestSelectedCapture),
               "the selected World row is captured");
        row = RowFor(OutlinerWorldItemKey);
        const auto bounds = row != nullptr ? row->GetGeometry().WindowBounds()
                                           : Result<Box2<float>>::Failure(ErrorCode::NotFound);
        bool clicked = false;
        if (bounds) {
            const Vec2 point = bounds.Value().Center();
            clicked =
                application->RoutePointer(
                    {.type = ui::PointerEventType::Down, .position = point}) &&
                application->RoutePointer({.type = ui::PointerEventType::Up, .position = point}) &&
                application->RoutePointer({.type = ui::PointerEventType::Down,
                                           .position = point,
                                           .clickCount = WorldSelfTestDoubleClick}) &&
                application->RoutePointer({.type = ui::PointerEventType::Up, .position = point});
        }

        expect(clicked && context.panels->IsOpen(ShellWorldSettingsPanelId),
               "double-clicking the World row opens the World Settings panel");
        expect(closePanel(), "the World Settings panel closes after the double-click");
    }

    // 자식 Actor를 World 줄에 놓으면 떼기다(UE World 줄 drop = 뿌리) — Undo로 부착을 되돌린다.
    auto operation = SharedPtr<OutlinerDragOperation>::TryMake(allocator_, allocator_, shaper_);
    const ObjectHandle dragged[] = {child};
    const bool made =
        operation &&
        operation.Value()->Initialize(dragged, {}, Text::FromValue(childLabel.View())).IsOk();
    if (expect(made, "a World row drag operation is made")) {
        ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = operation.Value()};
        expect(DragOverRow(OutlinerWorldItemKey, event) == ui::DragOverReply::Accept,
               "the World row accepts an attached actor");
        const usize undoBeforeDrop = document->History().UndoCount();
        expect(DropOnRow(OutlinerWorldItemKey, event), "the World row takes the drop");
        FlushRebuild();
        const uint32 detached = model_.FindByActor(child);
        expect(detached != OutlinerNoItem && model_.Item(detached).parent == OutlinerNoItem &&
                   AttachParentActor(*world, child).IsNull() &&
                   document->History().UndoCount() == undoBeforeDrop + 1,
               "dropping an actor on the World row detaches it to the root");
        expect(DragOverRow(OutlinerWorldItemKey, event) == ui::DragOverReply::Reject,
               "the World row refuses an actor already at the root");
        LeaveDropTarget(event);
        Step(true);
        FlushRebuild();
        expect(AttachParentActor(*world, child) == parent, "undo attaches the dropped actor again");
    }

    // 고르지 않은 행을 끌기 시작하면 그 행을 고른다(UE 누름 선택). 접힌 부모에 놓아 부착하면 새
    // 부모가 펼쳐지고 옮긴 항목이 보이며 선택이 남는다(UE SSceneOutliner Moved 처리).
    SelectOnlyRow(OutlinerWorldItemKey);
    const ui::PointerReply begun = BeginRowDrag(childKey, ui::PointerEvent{});
    expect(begun.handled && begun.beginDrag && tree_->IsSelected(childKey) &&
               tree_->SelectedKeys().Size() == 1 && document->Selection().Count() == 1 &&
               document->Selection().Contains(child),
           "dragging an unselected row selects it");
    if (begun.beginDrag) {
        ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = begun.beginDrag};
        expect(DropOnRow(OutlinerWorldItemKey, event), "the World row takes the selected drag");
        FlushRebuild();
        WarnOutlinerFailure(tree_->SetExpanded(parentKey, false), "collapse the self-test parent");
        expect(AttachParentActor(*world, child).IsNull() && !tree_->IsExpanded(parentKey),
               "the dragged actor is at the root and the old parent is collapsed");
        expect(DragOverRow(parentKey, event) == ui::DragOverReply::Accept &&
                   DropOnRow(parentKey, event),
               "the collapsed parent takes the drop");
        FlushRebuild();
        expect(AttachParentActor(*world, child) == parent && tree_->IsExpanded(parentKey) &&
                   tree_->FindIndex(childKey).IsOk() && tree_->IsSelected(childKey) &&
                   document->Selection().Contains(child),
               "attaching by drop expands the new parent and keeps the moved actor selected");
        LeaveDropTarget(event);
    }

    return passed;
}

} // namespace rocks::editor
