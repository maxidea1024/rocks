#include "OutlinerView.h"

#include "../Placement/PlacementMenus.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Outliner 본체의 레벨 흐름 self-test다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD70 —
// self- test 프로젝트에서만): 레벨을 만들어 열고 Actor 둘을 Spawn → 부착 → 이름 바꾸기 → 고르기
// 양방향 → 지우기 → Undo → 저장 → 닫고 다시 열기를 화면 경로(트리 선택·이름 확정·지우기·문맥 메뉴
// Undo)로 하고 모델·트리 보이는 줄로 확인한 뒤 레벨을 닫는다(셸 self-test는 레벨 없는 상태를 다시
// 본다).
namespace rocks::editor {

namespace {

// 만들 레벨 경로다(STD68 — 차 있으면 복제 이름 규칙의 첫 빈 경로).
constexpr StringView SelfTestLevelPath = "/Game/Maps/SelfTestLevel";
// 바꿀 이름이다.
constexpr StringView SelfTestRenamedLabel = "SelfTestParent";
// 저장·다시 열기에 쓰는 폴더의 이름이다(ActorFolders::DefaultName에 번호).
constexpr StringView SelfTestFolderLabel = "NewFolder1";
// 배치 메뉴 길이다(36장 36.4절 — PA3b): Outliner 문맥 메뉴 Place Actor → Lights → Point Light.
constexpr StringView SelfTestPlaceSubMenu = "Place Actor";
constexpr StringView SelfTestPlaceCategory = "Lights";
constexpr StringView SelfTestPlaceItem = "Point Light";

// root 아래에서 글이 label인 메뉴 행을 찾는다(깊이 우선 — 없으면 null).
ui::MenuRow* FindOutlinerSelfTestRow(ui::Element* root, StringView label) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuRow* found = FindOutlinerSelfTestRow(root->ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool OutlinerView::CheckRecentPlaced() noexcept {
    // Add 메뉴를 이 패널의 레벨 편집 문맥으로 채워 Recent 묶음의 바로 둔 행을 본다(분류는 하위 메뉴
    // 행이라 Point Light 행은 Recent에서만 나온다).
    if (menus_ == nullptr || !contextMenu_) {
        return false;
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return false;
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    MenuFillContext fill;
    if (!fill.Add(menuContext_) || !menus_->Fill(ShellAddQuickMenuName, menu, fill)) {
        return false;
    }

    auto panel = menu.MakePanel();
    return panel && FindOutlinerSelfTestRow(panel.Value().Get(), SelfTestPlaceItem) != nullptr;
}

bool OutlinerView::CheckLevelFlow(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(assets_ != nullptr && !session_.IsOpen(),
                "the Outliner level flow starts without a level and with an asset session")) {
        return false;
    }

    // 만들고 연다(레벨 바뀜 → 다시 만들기, 빈 레벨이다).
    AssetOperationReport report(allocator_);
    AssetDiagnostic failure;
    if (!expect(assets_->CreateLevel(SelfTestLevelPath, report).IsOk(),
                "the self-test level is created") ||
        !expect(session_.Open(report.id, &failure).IsOk() && session_.Document() != nullptr,
                "the self-test level opens")) {
        return false;
    }

    const AssetId level = report.id;
    FlushRebuild();
    expect(model_.ItemCount() == 0 && stack_->GetVisibility() == ui::Visibility::Visible,
           "the Outliner shows the empty level");

    // Actor 둘을 Spawn한다 → 행 둘. 빈 Actor에 SceneComponent를 더하면 루트가 되어(17장 17.11절
    // c3 개정 20, UE AddNewSubobject) 부착할 수 있다.
    World& world = *session_.GetWorld();
    const auto header = [this]() noexcept {
        WorldDocument& document = *session_.Document();
        return CommandHeader{.requestId = ++requestId_,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };
    const auto spawn = [this, &header]() noexcept {
        // 열린 레벨에 둔다(SpawnParams::level이 null이면 영구 Level이라 Outliner에 없다).
        SpawnParams params;
        params.level = session_.Level();
        const CommandResult spawned =
            session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
        WarnOutlinerCommand(spawned, "spawn a self-test actor");
        if (spawned.status != CommandStatus::Success) {
            return ObjectHandle{};
        }

        const CommandResult rooted = session_.StructureCommands().AddComponent(
            header(), spawned.created, ObjectTypeIdOf<SceneComponent>());
        WarnOutlinerCommand(rooted, "add the root of a self-test actor");
        return rooted.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    };
    const ObjectHandle parent = spawn();
    const ObjectHandle child = spawn();
    FlushRebuild();
    const auto keyOf = [this](ObjectHandle actor) noexcept {
        const uint32 index = model_.FindByActor(actor);
        return index != OutlinerNoItem ? model_.Item(index).key : uint64{0};
    };
    const auto listed = [this, &keyOf](ObjectHandle actor) noexcept {
        const uint64 key = keyOf(actor);
        return key != 0 && tree_->FindIndex(key).IsOk();
    };
    expect(!parent.IsNull() && !child.IsNull() && model_.ItemCount() == 2 && listed(parent) &&
               listed(child),
           "the Outliner lists the two spawned actors");

    // 부착 → 자식 행(부모를 펼치면 보인다).
    WorldDocument* document = session_.Document();
    const ObjectHandle dragged[] = {child};
    expect(OutlinerActions::CheckAttach(world, dragged, parent) == ActorAttachCheck::Allowed,
           "the Outliner allows attaching one actor to another");
    WarnOutlinerCommand(OutlinerActions::Attach(Target(), document->Revision(), dragged, parent),
                        "attach the self-test actor");
    FlushRebuild();
    const uint32 parentIndex = model_.FindByActor(parent);
    const uint32 childIndex = model_.FindByActor(child);
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), true), "expand the self-test parent");
    expect(childIndex != OutlinerNoItem && model_.Item(childIndex).parent == parentIndex &&
               model_.RootCount() == 1 && listed(child),
           "the attached actor is a child row");

    // World 줄(41장 41.4절 8) — 끝나면 같은 부착이다.
    expect(CheckWorldRow(parent, child, context),
           "the Outliner World row opens World Settings and detaches dropped actors");
    FlushRebuild();

    // 이름 바꾸기 확정(행 편집 상자의 확정 경로) → label.
    CommitRename(keyOf(parent), SelfTestRenamedLabel, ui::TextCommitReason::Enter);
    FlushRebuild();
    const uint32 renamed = model_.FindByActor(parent);
    expect(renamed != OutlinerNoItem && model_.Item(renamed).label.View() == SelfTestRenamedLabel,
           "renaming in the Outliner changes the actor label");

    // 고르기: 트리 → 문서 선택, 문서 선택 → 트리.
    const usize undoBeforeSelect = document->History().UndoCount();
    SelectOnlyRow(keyOf(parent));
    expect(document->Selection().Count() == 1 && document->Selection().Contains(parent),
           "selecting a row selects the actor");
    expect(document->History().UndoCount() == undoBeforeSelect + 1,
           "selecting one row records one selection change");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    expect(tree_->SelectedKeys().Size() == 1 && tree_->IsSelected(keyOf(child)),
           "the tree follows the document selection");

    // 접기: 다시 채움이 숨은 자식을 트리 선택에서 빼도 문서 선택은 그대로다(UE Direct 무시).
    // 다시 펼치면 트리가 문서 선택을 다시 보인다.
    const usize undoBeforeCollapse = document->History().UndoCount();
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), false), "collapse the self-test parent");
    WarnOutlinerFailure(tree_->Arrange(tree_->GetGeometry()), "arrange the collapsed tree");
    expect(!tree_->IsSelected(keyOf(child)) && document->Selection().Count() == 1 &&
               document->Selection().Contains(child) &&
               document->History().UndoCount() == undoBeforeCollapse,
           "collapsing a parent keeps the hidden child selected in the level");
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), true), "expand the self-test parent");
    expect(tree_->IsSelected(keyOf(child)), "expanding the parent shows the child selected again");

    // 밖에서 고른 항목이 접힌 부모 아래면 부모를 펼쳐 보인다(36장 36.3절 17 — UE
    // ScrollItemIntoView).
    const ObjectHandle parentOnly[] = {parent};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), parentOnly),
                        "select the self-test parent");
    FlushRebuild();
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), false), "collapse the self-test parent");
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    FlushRebuild();
    expect(tree_->IsExpanded(keyOf(parent)) && tree_->IsSelected(keyOf(child)) &&
               !revealSelectionPending_,
           "selecting a hidden child from outside expands its parent and shows it");

    // 선택 명령(36장 36.4절 PA4a) — 끝나면 자식 하나가 골라져 있다.
    expect(CheckSelectCommands(parent, child), "the selection commands change the level selection");
    FlushRebuild();

    // Actor Options(36장 36.4절 PA4b) — 끝나면 같은 부착에 자식 하나가 골라져 있다.
    expect(CheckActorOptions(parent, child, context),
           "the Actor Options section attaches and detaches the selected actors");
    FlushRebuild();
    expect(CheckAssetOptions(child, context),
           "the Asset Options section browses to and edits the referenced assets");
    FlushRebuild();
    expect(CheckVisibility(parent, child, context),
           "the Outliner eyes hide and show actors in the editor");
    FlushRebuild();
    expect(CheckFolders(parent, child, context),
           "the Outliner folders hold, move and release actors");
    FlushRebuild();
    expect(CheckLevelScriptRow(parent, child, context),
           "the Outliner lists, selects and removes the level script");
    FlushRebuild();
    expect(!context.hasScripts || CheckSparksLevelScript(child, context),
           "the Outliner adds actors to a Sparks level script and asks before deleting them");
    FlushRebuild();

    // 하나 고름 → Rename 켜짐(재지정 가능한 바인딩 — 26장 STD88).
    expect(commands_ && commands_->IsEnabled(GenericRenameCommand),
           "Rename is enabled with one selected actor");

    expect(CheckDuplicateCommand(parent, child, context),
           "the Outliner duplicates the selected actor and explains what it cannot duplicate");
    FlushRebuild();

    // 지우기(고른 자식 — Delete 바인딩 chord를 범위 목록에 Process) → 행 하나, 문맥 메뉴 Undo → 둘.
    expect(commands_ &&
               commands_->Process(CommandShortcut(*commands_, GenericDeleteCommand), false),
           "the Delete chord runs the Outliner Delete command");
    FlushRebuild();
    expect(model_.ItemCount() == 1, "deleting the selected actor leaves one row");
    expect(CanStep(true), "the Outliner menu can undo the delete");
    Step(true);
    FlushRebuild();
    const uint32 restored = model_.FindByActor(child);
    expect(model_.ItemCount() == 2 && restored != OutlinerNoItem &&
               model_.Item(restored).parent == model_.FindByActor(parent),
           "undo brings the deleted child back under its parent");

    // 배치(36장 36.4절 — PA3b): 문맥 메뉴 Place Actor → Lights → Point Light 행을 실제로 누르면
    // 열린 레벨에 행이 생기고 그 행이 골라지며(밖에서 바뀐 선택 — 보이기 일까지 한다) Add 메뉴
    // Recent에 Point Light가 생긴다. Undo로 행이 사라진다.
    expect(PlacementMenus::CanPlace(menuContext_), "placing is enabled with an open level");
    const usize undoBeforePlace = document->History().UndoCount();
    const bool menuOpened =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer);
    ui::MenuRow* placeRow =
        menuOpened ? FindOutlinerSelfTestRow(contextMenu_->MenuContent(), SelfTestPlaceSubMenu)
                   : nullptr;
    const bool placeOpened =
        placeRow != nullptr && placeRow->HasSubMenu() && placeRow->OpenSubMenuFocused(0).IsOk();
    ui::MenuRow* lightsRow =
        placeOpened ? FindOutlinerSelfTestRow(placeRow->MenuContent(), SelfTestPlaceCategory)
                    : nullptr;
    const bool lightsOpened =
        lightsRow != nullptr && lightsRow->HasSubMenu() && lightsRow->OpenSubMenuFocused(0).IsOk();
    ui::MenuRow* itemRow =
        lightsOpened ? FindOutlinerSelfTestRow(lightsRow->MenuContent(), SelfTestPlaceItem)
                     : nullptr;
    expect(itemRow != nullptr && itemRow->IsEnabled(),
           "the Outliner menu has Place Actor > Lights > Point Light enabled");
    if (itemRow != nullptr) {
        itemRow->Invoke();
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    FlushRebuild();
    const Span<const ObjectHandle> placedSelection = document->Selection().Elements();
    const ObjectHandle placed = placedSelection.Size() == 1 ? placedSelection[0] : ObjectHandle{};
    const uint64 placedKey = placed.IsNull() ? 0 : keyOf(placed);
    expect(!placed.IsNull() && model_.ItemCount() == 3 && placedKey != 0 && listed(placed) &&
               tree_->IsSelected(placedKey) && !revealSelectionPending_ &&
               document->History().UndoCount() == undoBeforePlace + 1,
           "the Point Light menu item places a selected row in the open level");
    expect(CheckRecentPlaced(), "the Add menu Recent section shows the placed Point Light");
    Step(true);
    FlushRebuild();
    expect(model_.ItemCount() == 2 &&
               (placed.IsNull() || model_.FindByActor(placed) == OutlinerNoItem),
           "undo removes the placed actor");

    // 부모를 폴더에 넣어 둔다(저장·다시 열기 뒤에도 있어야 한다 — 46.7절).
    const ObjectHandle foldered[] = {parent};
    Guid savedFolder;
    WarnOutlinerCommand(
        OutlinerFolderActions::Create(Target(), document->Revision(), foldered, {}, savedFolder),
        "put the self-test parent in a folder");
    FlushRebuild();

    // 저장 → 깨끗, 닫고 다시 열기 → 같은 label·부착·폴더.
    expect(session_.Save(&failure).IsOk() && !session_.IsDirty(), "the self-test level saves");
    expect(session_.Close().IsOk() && session_.Open(level, &failure).IsOk(),
           "the self-test level reopens");
    FlushRebuild();
    uint32 reopenedParent = OutlinerNoItem;
    for (uint32 i = 0; i < model_.ItemCount(); ++i) {
        if (model_.Item(i).label.View() == SelfTestRenamedLabel) {
            reopenedParent = i;
        }
    }

    bool reattached = false;
    for (uint32 i = 0; i < model_.ItemCount(); ++i) {
        reattached = reattached ||
                     (reopenedParent != OutlinerNoItem && model_.Item(i).parent == reopenedParent);
    }

    const uint32 reopenedFolder = model_.FindByFolder(savedFolder);
    expect(model_.ItemCount() == 3 && reopenedParent != OutlinerNoItem && reattached &&
               reopenedFolder != OutlinerNoItem &&
               model_.Item(reopenedParent).parent == reopenedFolder &&
               model_.Item(reopenedFolder).label.View() == SelfTestFolderLabel,
           "the reopened level keeps the label, the attachment and the folder");

    // 레벨을 닫는다(셸 self-test가 레벨 없는 상태를 본다).
    expect(session_.Close().IsOk(), "the self-test level closes");
    FlushRebuild();
    expect(model_.ItemCount() == 0 && empty_->GetVisibility() != ui::Visibility::Collapsed,
           "the Outliner returns to no level");
    return passed;
}

} // namespace rocks::editor
