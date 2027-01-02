#include "LevelActorMenu.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerActions.h"
#include "../Outliner/OutlinerView.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/World.h>

// 고른 Actor의 Asset Options 묶음이다(Docs/Design/RocksStrata
// 36.3절 20 — UE LevelEditorContextMenu.cpp 284–333행, LevelEditorActions.cpp EditAsset_Clicked·
// FindInContentBrowser_Clicked). Browse to Asset(s)와 Edit {Name}·Edit Multiple Assets다.
namespace rocks::editor {

namespace level_actor_menu_assets_file {

namespace {

// 참조 하나의 Edit 행 글이다(UE EditAssociatedAsset).
constexpr TextLiteral OutlinerEditAssociatedAssetText =
    Loc("LevelEditor.Outliner.EditAssociatedAsset", "Edit {Name}");
// Ctrl+E로 여럿을 열 때의 물음이다(UE OpenAllAssetEditors).
constexpr TextLiteral OutlinerOpenAllAssetEditorsText =
    Loc("LevelEditor.Outliner.OpenAllAssetEditors",
        "There is more than one referenced asset in the selection. Do you want to open them all "
        "for editing?");

} // namespace

} // namespace level_actor_menu_assets_file

using namespace level_actor_menu_assets_file;

bool LevelActorMenu::IndexedReferences(Array<AssetId>& out) const noexcept {
    out.Clear();
    World* world = args_.source->GetWorld();
    if (world == nullptr) {
        return false;
    }

    if (args_.context->assets == nullptr || args_.context->browsing == nullptr ||
        args_.context->kinds == nullptr) {
        if (!assetServicesWarned_) {
            assetServicesWarned_ = true;
            Log::Warning(LogLevelEditor, "The actor menu has no asset session, asset browsing or "
                                         "asset kinds; Asset Options are hidden");
        }

        return false;
    }

    // 프로젝트 에셋 세션이 열리지 않았거나 닫히는 중이면 색인이 없다 — 정상 상태라 묶음만 숨긴다.
    if (!args_.context->assets->IsOpen()) {
        return false;
    }

    Array<ObjectHandle> selected(allocator_);
    if (!SelectedActors(selected)) {
        return false;
    }

    Array<AssetId> referenced(allocator_);
    if (auto collected = OutlinerActions::ReferencedAssets(
            allocator_, *world, args_.source->Level(), selected.View(), referenced);
        !collected) {
        // 메뉴 하나를 여는 동안 채우기·canExecute가 여러 번 모은다 — 같은 문서 revision의 같은
        // 실패는 한 번만 알린다.
        const WorldDocument* document = args_.source->Document();
        const uint64 revision = document != nullptr ? document->Revision() : 0;
        if (!referencesFailureWarned_ || referencesFailureRevision_ != revision) {
            referencesFailureWarned_ = true;
            referencesFailureRevision_ = revision;
            Log::Warning(LogLevelEditor,
                         "The actor menu could not collect the referenced assets ({Error})",
                         ErrorCodeName(collected.Error()));
        }

        return false;
    }

    referencesFailureWarned_ = false;

    // 색인에 없는 참조는 찾아가거나 열 수 없다(Reference Viewer의 Missing 몫).
    const AssetIndex& index = args_.context->assets->Service().Index();
    for (const AssetId asset : referenced) {
        if (index.FindById(asset) && !out.TryPushBack(asset)) {
            Log::Warning(LogLevelEditor, "The actor menu referenced assets could not be listed");
            out.Clear();
            return false;
        }
    }

    return true;
}

void LevelActorMenu::FillAssetOptions(ui::MenuBuilder& menu) noexcept {
    Array<AssetId> assets(allocator_);
    // 참조가 없으면 묶음이 없다(UE 오른쪽 누름 메뉴 조건).
    if (!commands_ || !IndexedReferences(assets) || assets.IsEmpty()) {
        return;
    }

    menu.AddCommand(LevelEditorBrowseToAssetCommand, *commands_, ui::MenuCheckKind::None,
                    ui::icons::BrowseContent);
    if (assets.Size() > 1) {
        menu.AddCommand(LevelEditorEditAssetsCommand, *commands_);
        return;
    }

    // 하나면 "Edit {Name}"과 그 종류 아이콘이다(명령은 Edit Asset — 툴팁은 명령 설명).
    auto entry = args_.context->assets->Service().Index().FindById(assets[0]);
    if (!entry) {
        return;
    }

    auto path = ParseLogicalPath(allocator_, entry.Value()->path.View());
    if (!path) {
        Log::Warning(LogLevelEditor, "The actor menu could not read the path of {Asset} ({Error})",
                     assets[0], ErrorCodeName(path.Error()));
        return;
    }

    const ui::CommandInfo* info = commands_->Definitions().Find(LevelEditorEditAssetCommand);
    ui::MenuAction action =
        info != nullptr
            ? CommandMenuAction(*commands_, LevelEditorEditAssetCommand, info->description)
            : CommandMenuAction(*commands_, LevelEditorEditAssetCommand);
    const AssetKindDesc* kind = args_.context->kinds->Find(entry.Value()->type);
    if (kind != nullptr) {
        action.icon = kind->icon;
    }

    menu.AddEntry(Text::Format(Text(OutlinerEditAssociatedAssetText),
                               {{"Name", Text::FromValue(path.Value().Name())}}),
                  Move(action), CommandShortcut(*commands_, LevelEditorEditAssetCommand));
}

bool LevelActorMenu::CanBrowseToAssets() const noexcept {
    Array<AssetId> assets(allocator_);
    return IndexedReferences(assets) && !assets.IsEmpty();
}

void LevelActorMenu::BrowseToAssets() noexcept {
    Array<AssetId> assets(allocator_);
    if (!IndexedReferences(assets) || assets.IsEmpty()) {
        return;
    }

    if (auto shown = args_.context->browsing->ShowAssets(assets.View()); !shown) {
        Log::Warning(LogLevelEditor,
                     "The actor menu could not browse to the referenced assets ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool LevelActorMenu::CanEditAssets() const noexcept {
    Array<AssetId> assets(allocator_);
    if (!IndexedReferences(assets)) {
        return false;
    }

    const AssetIndex& index = args_.context->assets->Service().Index();
    for (const AssetId asset : assets) {
        auto entry = index.FindById(asset);
        if (entry && args_.context->kinds->CanOpen(entry.Value()->type)) {
            return true;
        }
    }

    return false;
}

void LevelActorMenu::EditAssets(bool confirm) noexcept {
    Array<AssetId> assets(allocator_);
    if (!IndexedReferences(assets) || assets.IsEmpty()) {
        return;
    }

    if (confirm && assets.Size() > 1) {
        ConfirmEditAssets();
        return;
    }

    OpenAssets(assets.View());
}

void LevelActorMenu::OpenAssets(Span<const AssetId> assets) noexcept {
    const AssetIndex& index = args_.context->assets->Service().Index();
    for (const AssetId asset : assets) {
        auto entry = index.FindById(asset);
        if (!entry) {
            continue;
        }

        const TypeId type = entry.Value()->type;
        if (!args_.context->kinds->CanOpen(type)) {
            Log::Info(LogLevelEditor, "The actor menu skips {Asset}: no editor opens its kind",
                      entry.Value()->path.View());
            continue;
        }

        // 여는 쪽이 실패를 대화상자로 이미 알린다(AssetOpener 계약) — 여기는 로그만 남긴다.
        if (auto opened = args_.context->kinds->Open(type, asset); !opened) {
            Log::Warning(LogLevelEditor, "The actor menu could not open {Asset} ({Error})",
                         entry.Value()->path.View(), ErrorCodeName(opened.Error()));
        }
    }
}

void LevelActorMenu::ConfirmEditAssets() noexcept {
    CloseEditConfirm();
    Result<void> shown = Result<void>::Success();
    auto token = SharedPtr<EditConfirmToken>::TryMake(allocator_);
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, args_.context->shaper, OutlinerView::ClipboardPlatform());
    if (!token) {
        shown = Result<void>::Failure(token.Error());
    } else if (!dialog) {
        shown = Result<void>::Failure(dialog.Error());
    } else {
        // 제목은 UE FMessageDialog::Open 기본처럼 비워 둔다(36.6절 32).
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Warning,
                                            .type = ui::AppMessageType::YesNo,
                                            .message = Text(OutlinerOpenAllAssetEditorsText)});
    }

    if (shown) {
        editConfirmToken_ = Move(token.Value());
        editConfirm_ = dialog.Value();
        shown = dialog.Value()->Show(
            *args_.owner, ui::MessageDialog::ResultCallback::CreateWeakLambda(
                              editConfirmToken_, [this](ui::AppReturnType result) noexcept {
                                  HandleEditConfirmed(result == ui::AppReturnType::Yes);
                              }));
        if (!shown) {
            editConfirm_.Reset();
            editConfirmToken_.Reset();
        }
    }

    if (!shown) {
        Log::Warning(LogLevelEditor, "The actor menu could not ask to open the assets ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void LevelActorMenu::HandleEditConfirmed(bool yes) noexcept {
    editConfirm_.Reset();
    if (!yes) {
        return;
    }

    // 대답 때 다시 모은 참조를 연다(물은 동안 선택이 바뀌었을 수 있다).
    Array<AssetId> assets(allocator_);
    if (IndexedReferences(assets)) {
        OpenAssets(assets.View());
    }
}

void LevelActorMenu::CloseEditConfirm() noexcept {
    // 표지를 먼저 놓아 닫힘 처리가 대답으로 돌지 않게 한다.
    editConfirmToken_.Reset();
    if (!editConfirm_) {
        return;
    }

    const SharedPtr<ui::MessageDialog> dialog = Move(editConfirm_);
    if (auto closed = dialog->Close(); !closed) {
        Log::Warning(LogLevelEditor,
                     "The actor menu confirmation dialog could not be closed ({Error})",
                     ErrorCodeName(closed.Error()));
    }
}

} // namespace rocks::editor
