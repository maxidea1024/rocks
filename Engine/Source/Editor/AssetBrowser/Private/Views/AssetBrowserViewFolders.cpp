#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserCommands.h"
#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserFolderRow.h"
#include "AssetBrowserMenus.h"
#include "AssetBrowserTexts.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <AssetDatabase/DuplicateNameSequence.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/RevealInFileManager.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>

// Asset Browser 본체의 폴더 트리·폴더 메뉴 부분이다(Docs/Design/RocksStrata 36장 STD182·STD183 —
// UE SPathView·FPathContextMenu): 트리 오른쪽 누름과 폴더 카드가 여는 폴더 메뉴, 임시 새 폴더(트리
// 행·자산 보기 카드 이름 편집 — Enter면 만들고 Esc·초점 잃음이면 버린다), 트리 폴더 이름 바꾸기.
namespace rocks::editor {

namespace {

constexpr TextLiteral FolderAddImportText =
    Loc("AssetBrowser.Menu.AddImportContent", "Add/Import Content");
constexpr TextLiteral FolderShowInExplorerToolTipText =
    Loc("AssetBrowser.Menu.ShowInExplorerToolTip",
        "Finds this folder on disk and shows it in the file manager.");
constexpr TextLiteral FolderCopyPathToolTipText =
    Loc("AssetBrowser.Menu.CopyFolderPathToolTip", "Copies the folder paths to the clipboard.");
constexpr TextLiteral FolderRenameToolTipText =
    Loc("AssetBrowser.Menu.RenameFolderToolTip", "Rename the selected folder.");
constexpr TextLiteral FolderReferenceToolTipText =
    Loc("AssetBrowser.Menu.FolderReferenceViewerToolTip",
        "Shows the references of all assets in the selected folders.");
// UE FPathContextMenu Save All 문구다.
constexpr TextLiteral FolderSaveAllText = Loc("AssetBrowser.Menu.SaveFolder", "Save All");
constexpr TextLiteral FolderSaveAllToolTipText =
    Loc("AssetBrowser.Menu.SaveFolderToolTip", "Saves all modified assets in this folder.");
// UE FPathContextMenu Delete 툴팁이다.
constexpr TextLiteral FolderDeleteToolTipText =
    Loc("AssetBrowser.Menu.DeleteFolderToolTip", "Removes this folder and all assets it contains.");

// Copy Path 줄 사이 구분이다(UE처럼 폴더마다 한 줄).
constexpr StringView FolderPathLineBreak = "\n";
// self-test 폴더 메뉴 캡처 파일 이름과 트리 쪽 여는 자리다(36.4절).
constexpr StringView FolderMenuCaptureFileName = "AssetBrowserFolderMenu.ppm";
// 지울 수 있는 폴더(마운트 뿌리 아님)에서 연 폴더 메뉴 캡처다(Delete가 켜진 모양).
constexpr StringView FolderDeleteMenuCaptureFileName = "AssetBrowserFolderDeleteMenu.ppm";
constexpr Vec2 FolderMenuCaptureOffset{60.0f, 90.0f};
// self-test가 트리 새 폴더·이름 바꾸기에 붙이는 이름이다.
constexpr StringView SelfTestTreeFolderName = "SelfTestTreeFolder";
constexpr StringView SelfTestTreeRenamedName = "SelfTestTreeRenamed";

Delegate<bool()> FolderMenuEnabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

} // namespace

uint32 AssetBrowserView::FolderOfKey(uint64 key) const noexcept {
    if (key == 0) {
        return CurrentFolder();
    }

    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    return entry.IsValid() && entry.folder ? entry.index : AssetBrowserNoFolder;
}

bool AssetBrowserView::IsPendingFolder(uint64 key) const noexcept {
    return key != 0 && key == folderCreateKey_;
}

bool AssetBrowserView::CanCreateFolderAt(uint64 key) const noexcept {
    const uint32 folder = FolderOfKey(key);
    return folder != AssetBrowserNoFolder && !model_.Folder(folder)->pending && createKey_ == 0 &&
           folderCreateKey_ == 0 && CanImportInto(model_.Folder(folder)->path.View());
}

void AssetBrowserView::ClearFolderCreate() noexcept {
    folderCreateKey_ = 0;
    folderCreateUser_ = 0;
    folderCreateParentKey_.Clear();
    folderCreateName_.Clear();
    folderCreateInTree_ = false;
}

void AssetBrowserView::CreateFolderAt(uint64 key, bool inTree, uint32 user) noexcept {
    RebuildIfStale();
    if (!CanCreateFolderAt(key)) {
        return;
    }

    // 부모가 지금 폴더가 아니면 자산 보기에 카드가 없다 — 트리에서 이름 짓는다(STD183).
    const uint32 parent = FolderOfKey(key);
    const bool tree = inTree || parent != CurrentFolder();
    // 기본 이름은 "NewFolder"이고, 차 있으면 복제 이름 규칙의 다음 후보다(UE
    // CreateUniqueAssetName — 22.3절).
    DuplicateNameSequence names(AssetBrowserNewFolderName);
    String name(allocator_);
    Result<uint32> added = Result<uint32>::Failure(ErrorCode::AlreadyExists);
    for (uint32 attempt = 0;
         attempt < MaxDuplicateNameAttempts && !added && added.Error() == ErrorCode::AlreadyExists;
         ++attempt) {
        if (auto next = names.Next(name); !next) {
            added = Result<uint32>::Failure(next.Error());
            break;
        }

        added = model_.AddPendingFolder(parent, name.View());
    }

    if (!added || !folderCreateParentKey_.TryAssign(model_.Folder(parent)->key.View()) ||
        !folderCreateName_.TryAssign(name.View())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not add the new folder ({Error})",
                     ErrorCodeName(added ? ErrorCode::OutOfMemory : added.Error()));
        ClearFolderCreate();
        Rebuild();
        return;
    }

    folderCreateKey_ = model_.Folder(added.Value())->viewKey;
    folderCreateUser_ = user;
    folderCreateInTree_ = tree;
    if (tree) {
        RevealFolderTree();
        // 자산 보기는 카드를 빼고 다시 모은다(RefreshAssets — 편집기는 트리 행 하나).
        RefreshAssets(true);
        KeepFolderEditing();
        return;
    }

    RefreshAssets(true);
    ui::ListView* view = AssetView();
    view->ClearSelection();
    if (auto selected = view->SetItemSelection(folderCreateKey_, true); !selected) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not select the new folder ({Error})",
                     ErrorCodeName(selected.Error()));
    }

    UpdateFooter();
    RequestReveal(folderCreateKey_, true, user);
}

void AssetBrowserView::FinishCreateFolder(StringView name, bool create) noexcept {
    const bool tree = folderCreateInTree_;
    const uint32 user = folderCreateUser_;
    const uint32 parent = model_.FindFolderByKey(folderCreateParentKey_.View());
    String path(allocator_);
    const bool built = parent != AssetBrowserNoFolder &&
                       path.TryAssign(model_.Folder(parent)->path.View()).IsOk() &&
                       path.TryAppend("/").IsOk() && path.TryAppend(name).IsOk();
    // 임시 폴더는 다시 만든 모델에서 빠진다.
    ClearFolderCreate();
    if (!create) {
        Rebuild();
        return;
    }

    if (!built || !actions_) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not create the new folder '{Name}'",
                     name);
        Rebuild();
        return;
    }

    AssetBrowserView* self = this;
    auto started = actions_->CreateFolder(
        path.View(), AssetBrowserActions::DoneCallback::CreateLambda(
                         [self, tree, user](const AssetBrowserActionResult& result) noexcept {
                             self->OnFolderCreated(result, tree, user);
                         }));
    if (!started) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not start to create the folder '{Path}' ({Error})",
                     path.View(), ErrorCodeName(started.Error()));
        Rebuild();
    }
}

void AssetBrowserView::OnFolderCreated(const AssetBrowserActionResult& result, bool navigate,
                                       uint32 user) noexcept {
    // 실패면 바뀐 것이 없다 — 임시 폴더만 지운다(실패 알림은 동작 흐름이 했다).
    if (!result.changed) {
        Rebuild();
        return;
    }

    // 트리에서 만들었으면 그 폴더로 간다(UE SPathView — 만든 폴더를 고른다).
    if (navigate && !result.select.IsEmpty()) {
        Rebuild();
        const uint32 folder = model_.FindFolderByPath(result.select[0].View());
        if (folder == AssetBrowserNoFolder) {
            Log::Warning(LogAssetBrowser, "The new folder '{Path}' is not in the Asset Browser",
                         result.select[0].View());
            return;
        }

        Navigate(folder, true);
        return;
    }

    actionUser_ = user;
    OnActionDone(result);
}

void AssetBrowserView::RestorePendingFolder() noexcept {
    if (folderCreateKey_ == 0) {
        return;
    }

    // 다시 만든 모델에 같은 부모·이름으로 다시 넣는다(목록 부품 키는 비교 키 해시라 같다).
    const uint32 parent = model_.FindFolderByKey(folderCreateParentKey_.View());
    auto added = parent != AssetBrowserNoFolder
                     ? model_.AddPendingFolder(parent, folderCreateName_.View())
                     : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!added) {
        Log::Info(LogAssetBrowser,
                  "The new folder '{Name}' could not be kept after the Asset Browser was rebuilt; "
                  "it is discarded ({Error})",
                  folderCreateName_.View(), ErrorCodeName(added.Error()));
        ClearFolderCreate();
        return;
    }

    folderCreateKey_ = model_.Folder(added.Value())->viewKey;
}

void AssetBrowserView::KeepFolderEditing() noexcept {
    if (folderCreateKey_ == 0) {
        return;
    }

    const uint64 key = folderCreateKey_;
    if (!folderCreateInTree_) {
        if (pendingKey_ == key) {
            return;
        }

        AssetBrowserAssetRow* row = AssetRowFor(key);
        const ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
        if (editor != nullptr && editor->IsInEditMode()) {
            return;
        }

        // 보기에 없으면(다른 폴더로 갔다) 버린다. 있으면 이름 편집을 다시 연다.
        ui::ListView* view = AssetView();
        if (!view || !view->FindIndex(key)) {
            Log::Info(LogAssetBrowser, "The new folder '{Name}' left the view and is discarded",
                      folderCreateName_.View());
            ClearFolderCreate();
            Rebuild();
            return;
        }

        RequestReveal(key, true, folderCreateUser_);
        return;
    }

    // 트리: 부모 사슬을 펼치고 임시 행을 고른다(고르기만 — 그 안으로 가지 않는다).
    const uint32 folder = model_.FindFolderByViewKey(key);
    Array<uint32> path(allocator_);
    if (folder == AssetBrowserNoFolder || !model_.PathTo(folder, path)) {
        Log::Info(LogAssetBrowser, "The new folder '{Name}' has no tree row and is discarded",
                  folderCreateName_.View());
        ClearFolderCreate();
        Rebuild();
        return;
    }

    folders_->Refresh();
    if (auto expanded = folders_->SetExpanded(AssetBrowserAllViewKey, true); !expanded) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not expand All ({Error})",
                     ErrorCodeName(expanded.Error()));
    }

    for (usize at = 0; at + 1 < path.Size(); ++at) {
        if (auto expanded = folders_->SetExpanded(model_.Folder(path[at])->viewKey, true);
            !expanded) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not expand a parent of the new folder ({Error})",
                         ErrorCodeName(expanded.Error()));
        }
    }

    syncingFolders_ = true;
    folders_->ClearSelection();
    const Result<void> selected = folders_->SetItemSelection(key, true);
    syncingFolders_ = false;
    if (!selected) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not select the new folder row ({Error})",
                     ErrorCodeName(selected.Error()));
    }

    AssetBrowserFolderRow* row = FolderRowFor(key);
    const ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (treePendingKey_ == key || (editor != nullptr && editor->IsInEditMode())) {
        return;
    }

    RequestTreeReveal(key, true, folderCreateUser_);
}

void AssetBrowserView::RequestTreeReveal(uint64 key, bool rename, uint32 user) noexcept {
    auto index = folders_ ? folders_->FindIndex(key) : Result<uint32>::Failure(ErrorCode::NotReady);
    if (!index) {
        Log::Warning(LogAssetBrowser,
                     "Asset Browser folder row {Key} is not shown and cannot be revealed", key);
        return;
    }

    if (auto scrolled = folders_->ScrollIndexIntoView(index.Value()); !scrolled) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not scroll to folder row {Key} ({Error})", key,
                     ErrorCodeName(scrolled.Error()));
    }

    // 행은 다음 배치에서 생긴다 — 본체 Arrange 끝에서 마친다(타이머 없음).
    treePendingKey_ = key;
    treePendingRename_ = rename;
    treePendingUser_ = user;
    treePendingArranges_ = 0;
    InvalidateLayout();
}

void AssetBrowserView::RunTreePending() noexcept {
    if (treePendingKey_ == 0) {
        return;
    }

    AssetBrowserFolderRow* row =
        folders_ && !folders_->IsRefreshPending() ? FolderRowFor(treePendingKey_) : nullptr;
    if (row) {
        const bool rename = treePendingRename_;
        treePendingKey_ = 0;
        if (rename) {
            row->BeginEditing(treePendingUser_);
        }

        return;
    }

    if (++treePendingArranges_ > AssetBrowserRevealMaxArranges) {
        Log::Warning(LogAssetBrowser,
                     "Asset Browser folder row {Key} got no row to reveal after {Count} layouts",
                     treePendingKey_, AssetBrowserRevealMaxArranges);
        treePendingKey_ = 0;
        return;
    }

    InvalidateLayout();
}

AssetBrowserFolderRow* AssetBrowserView::FolderRowFor(uint64 key) const noexcept {
    if (!folders_) {
        return nullptr;
    }

    for (usize at = 0; at < folders_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AssetBrowserFolderRow>(folders_->ChildAt(at));
        if (row && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 AssetBrowserView::FolderKeyAt(Vec2 window) const noexcept {
    const ui::TreeView* const trees[] = {favoriteTree_.Get(), folders_.Get()};
    for (const ui::TreeView* tree : trees) {
        if (tree == nullptr || !tree->GetGeometry().Contains(window)) {
            continue;
        }

        for (usize at = 0; at < tree->ChildCount(); ++at) {
            auto* row = ui::ElementCast<AssetBrowserFolderRow>(tree->ChildAt(at));
            if (row && row->GetGeometry().Contains(window)) {
                return row->Key();
            }
        }
    }

    return 0;
}

bool AssetBrowserView::CanRenameFolder(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    // 마운트 뿌리·임시 폴더·엔진 콘텐츠는 바꾸지 않는다(UE bCanBeModified).
    return found != nullptr && actions_ && !actions_->IsBusy() && !found->pending &&
           found->parent != AssetBrowserNoFolder && createKey_ == 0 && folderCreateKey_ == 0 &&
           found->IsWritable();
}

void AssetBrowserView::BeginFolderRename(uint32 folder, uint32 user) noexcept {
    if (!CanRenameFolder(folder)) {
        return;
    }

    RevealFolderTree();
    // 조상을 펼쳐 행이 보이게 한다(지금 폴더면 이미 펼쳐 있다).
    Array<uint32> path(allocator_);
    if (model_.PathTo(folder, path)) {
        for (usize at = 0; at + 1 < path.Size(); ++at) {
            if (auto expanded = folders_->SetExpanded(model_.Folder(path[at])->viewKey, true);
                !expanded) {
                Log::Warning(LogAssetBrowser,
                             "The Asset Browser could not expand a parent folder ({Error})",
                             ErrorCodeName(expanded.Error()));
            }
        }
    }

    treeRenameKey_ = model_.Folder(folder)->viewKey;
    RequestTreeReveal(treeRenameKey_, true, user);
}

bool AssetBrowserView::CanRenameFocused() const noexcept {
    return pointerInTree_ ? CanRenameFolder(CurrentFolder()) : MenuState().rename;
}

void AssetBrowserView::RenameFocused(uint32 user) noexcept {
    if (pointerInTree_) {
        BeginFolderRename(CurrentFolder(), user);
        return;
    }

    BeginRename(user);
}

void AssetBrowserView::OpenTreeMenu(Vec2 window, uint32 user) noexcept {
    RebuildIfStale();
    // 누른 행으로 간다(임시 행은 메뉴가 없다). 행 아래 빈 자리는 지금 폴더다(36.3절 2).
    const uint64 key = FolderKeyAt(window);
    if (IsPendingFolder(key)) {
        return;
    }

    if (key != 0) {
        const uint32 folder =
            key == AssetBrowserAllViewKey ? AssetBrowserNoFolder : model_.FindFolderByViewKey(key);
        if ((key == AssetBrowserAllViewKey || folder != AssetBrowserNoFolder) &&
            folder != CurrentFolder()) {
            Navigate(folder, true);
        }
    }

    const uint32 current = CurrentFolder();
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return;
    }

    menuFromTree_ = true;
    dropMenu_ = false;
    menuKey_ =
        current == AssetBrowserNoFolder ? AssetBrowserAllViewKey : model_.Folder(current)->viewKey;
    menuUser_ = user;
    if (auto opened = contextMenu_->OpenAt(inverse.Apply(window), user, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogAssetBrowser, "The Asset Browser folder menu could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

bool AssetBrowserView::SelectionIsFolders() const noexcept {
    const ui::ListView* view = AssetView();
    if (!view || view->SelectedKeys().IsEmpty()) {
        return false;
    }

    for (const uint64 key : view->SelectedKeys()) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || !entry.folder || model_.Folder(entry.index)->pending) {
            return false;
        }
    }

    return true;
}

bool AssetBrowserView::MenuFolders(Array<uint32>& out) const noexcept {
    if (menuFromTree_) {
        const uint32 folder = menuKey_ == AssetBrowserAllViewKey
                                  ? AssetBrowserNoFolder
                                  : model_.FindFolderByViewKey(menuKey_);
        if (folder != AssetBrowserNoFolder && !out.TryPushBack(folder)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser folder menu could not list its folder");
            return false;
        }

        return !out.IsEmpty();
    }

    return SelectedFolders(out);
}

bool AssetBrowserView::SelectedFolders(Array<uint32>& out) const noexcept {
    const ui::ListView* view = AssetView();
    if (!view || !SelectionIsFolders()) {
        return false;
    }

    // 보기 순서(정렬된 줄)대로다.
    for (const uint64 key : shown_) {
        if (!view->IsSelected(key)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (entry.IsValid() && entry.folder && !out.TryPushBack(entry.index)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser folder menu could not list its folders");
            return false;
        }
    }

    return !out.IsEmpty();
}

bool AssetBrowserView::EnterMenuFolder(uint64 folderKey) noexcept {
    if (folderKey == 0) {
        return true;
    }

    RebuildIfStale();
    const uint32 folder = FolderOfKey(folderKey);
    if (folder == AssetBrowserNoFolder) {
        Log::Warning(LogAssetBrowser, "The folder of menu target {Key} is no longer listed",
                     folderKey);
        return false;
    }

    if (folder != CurrentFolder()) {
        Navigate(folder, true);
    }

    return folder == CurrentFolder();
}

void AssetBrowserView::FillFolderMenuSection(AssetBrowserMenuSection section,
                                             ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    const uint32 user = menuUser_;
    const bool fromTree = menuFromTree_;
    Array<uint32> folders(allocator_);
    (void)MenuFolders(folders);
    const uint32 single = folders.Size() == 1 ? folders[0] : AssetBrowserNoFolder;
    const uint64 singleKey = single != AssetBrowserNoFolder ? model_.Folder(single)->viewKey : 0;
    switch (section) {
    case AssetBrowserMenuSection::FolderNew: {
        // All 행은 New Folder가 없다(STD182). 여럿을 고르면 꺼진다.
        if (folders.IsEmpty()) {
            break;
        }

        const bool enabled = singleKey != 0 && CanCreateFolderAt(singleKey);
        const Text folder = singleKey != 0 ? Text::FromValue(model_.Folder(single)->path.View())
                                           : Text(AssetBrowserAllText);
        menu.AddEntry(AssetBrowserNewFolderText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, singleKey, fromTree, user]() noexcept {
                               self->CreateFolderAt(singleKey, fromTree, user);
                           }),
                       .canExecute = FolderMenuEnabled(enabled),
                       .icon = AssetNewFolderIcon,
                       .toolTip = Text::Format(enabled ? AssetBrowserNewFolderToolTipText
                                                       : AssetBrowserNewFolderCannotText,
                                               {{"Folder", folder}})});
        break;
    }
    case AssetBrowserMenuSection::FolderOptions: {
        // Add/Import Content는 쓸 수 있는 폴더 하나일 때만 둔다(UE bCanBeModified).
        if (singleKey != 0 && model_.Folder(single)->IsWritable() && session_.CanImport()) {
            auto fill = ui::MenuFill::TryCreateLambda(
                allocator_, [self, singleKey](ui::MenuBuilder& sub) noexcept -> Result<void> {
                    self->FillFolderAddMenu(sub, singleKey);
                    return Result<void>::Success();
                });
            if (fill) {
                menu.AddSubMenu(FolderAddImportText, Move(fill.Value()),
                                {.icon = ui::icons::PlusCircle});
            } else {
                Log::Warning(LogAssetBrowser,
                             "The Asset Browser could not add the Add/Import Content submenu "
                             "({Error})",
                             ErrorCodeName(fill.Error()));
            }
        }

        menu.AddEntry(
            AssetBrowserShowInExplorerText,
            {.execute = Delegate<void()>::CreateLambda([self, singleKey]() noexcept {
                 self->ShowFolderInExplorer(self->FolderOfKey(singleKey));
             }),
             .canExecute = FolderMenuEnabled(singleKey != 0 && CanShowFolderInExplorer(single)),
             .icon = AssetShowOnDiskIcon,
             .toolTip = FolderShowInExplorerToolTipText});
        menu.AddEntry(AssetBrowserCopyPathText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->CopyFolderPaths(); }),
                       .canExecute = FolderMenuEnabled(!folders.IsEmpty()),
                       .icon = ui::icons::Copy,
                       .toolTip = FolderCopyPathToolTipText});
        // Rename은 폴더 하나일 때다(All 행에는 없다). 트리면 트리 행, 자산 보기면 카드에서
        // 편집한다.
        if (!folders.IsEmpty()) {
            const bool enabled = singleKey != 0 && CanRenameFolder(single);
            menu.AddEntry(ui::CommonText::Rename,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self, singleKey, fromTree, user]() noexcept {
                                   if (fromTree) {
                                       self->BeginFolderRename(self->FolderOfKey(singleKey), user);
                                   } else {
                                       self->BeginRename(user);
                                   }
                               }),
                           .canExecute = FolderMenuEnabled(enabled),
                           .icon = AssetRenameIcon,
                           .toolTip = FolderRenameToolTipText},
                          ShortcutOf(GenericRenameCommand));
        }

        AddFavoriteMenu(menu, folders.View());
        break;
    }
    case AssetBrowserMenuSection::FolderBulk: {
        // Save All은 폴더 아래 바뀐 에셋·레벨을 저장한다(36.3절 13). Delete는 폴더와 그 안 전부를
        // 지운다(36장 STD185). 둘 다 All 행과 쓸 수 없는 폴더(`/Engine` — UE bCanBeModified)에는
        // 없다. Reference Viewer는 폴더 아래 에셋 전부를 뿌리로 연다(UE Bulk Operations 순서 —
        // 쓸 수 없는 폴더에도 있다).
        const bool modifiable = !folders.IsEmpty() && AreFoldersModifiable(folders.View());
        if (modifiable && saving_ != nullptr) {
            menu.AddEntry(FolderSaveAllText,
                          {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                               self->RebuildIfStale();
                               Array<uint32> targets(self->allocator_);
                               if (self->MenuFolders(targets)) {
                                   self->SaveFolders(targets.View());
                               }
                           }),
                           .canExecute = FolderMenuEnabled(CanSaveFolders(folders.View())),
                           .icon = ui::icons::SaveAll,
                           .toolTip = FolderSaveAllToolTipText});
        }

        if (modifiable) {
            menu.AddEntry(ui::CommonText::Delete,
                          {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                               // 폴더 번호를 정하기 전에 다시 짓는다(Rebuild가 번호를 바꾼다 —
                               // 메뉴 키는 그대로다).
                               self->RebuildIfStale();
                               Array<uint32> targets(self->allocator_);
                               if (self->MenuFolders(targets)) {
                                   self->DeleteFolders(targets.View());
                               }
                           }),
                           .canExecute = FolderMenuEnabled(CanDeleteFolders(folders.View())),
                           .icon = ui::icons::Delete,
                           .toolTip = FolderDeleteToolTipText},
                          ShortcutOf(GenericDeleteCommand));
        }

        menu.AddEntry(AssetBrowserReferenceViewerCommandText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ShowFolderReferences(); }),
                       .canExecute = FolderMenuEnabled(CanShowFolderReferences()),
                       .icon = panel_icons::ReferenceViewer,
                       .toolTip = FolderReferenceToolTipText});
        break;
    }
    default:
        break;
    }
}

void AssetBrowserView::FillFolderAddMenu(ui::MenuBuilder& menu, uint64 folderKey) noexcept {
    const uint32 folder = FolderOfKey(folderKey);
    if (folder == AssetBrowserNoFolder) {
        return;
    }

    // Add 메뉴의 Folder 묶음은 빼고(맨 위 New Folder가 맡는다 — UE PathView 문맥) Get Content·
    // Basic·Advanced 차례다(33.12절 4).
    AssetBrowserView* self = this;
    const StringView path = model_.Folder(folder)->path.View();
    menu.BeginSection();
    menu.AddEntry(Text::Format(AssetBrowserImportToText, {{"Folder", Text::FromValue(path)}}),
                  {.execute = Delegate<void()>::CreateLambda([self, folderKey]() noexcept {
                       if (self->EnterMenuFolder(folderKey)) {
                           self->OpenImportDialog();
                       }
                   }),
                   .canExecute = FolderMenuEnabled(CanImportInto(path)),
                   .icon = AssetImportIcon});
    menu.BeginSection(AssetBrowserCreateBasicHeadingText);
    FillNewAssetEntries(menu, true, folderKey);
    menu.BeginSection(AssetBrowserCreateAdvancedHeadingText);
    FillNewAssetEntries(menu, false, folderKey);
}

bool AssetBrowserView::FolderDiskPath(uint32 folder, String& out) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return false;
    }

    // 디스크 경로는 그 마운트 콘텐츠 폴더 + 마운트 뒤 상대 경로다(UE
    // FPackageName::LongPackageNameToFilename).
    const StringView content = session_.Layout().ContentDirectory(found->mount);
    const StringView mount = session_.Layout().MountName(found->mount);
    const StringView path = found->path.View();
    if (content.IsEmpty() || path.ByteCount() < mount.ByteCount()) {
        return false;
    }

    const StringView relative =
        path.SliceBytes(mount.ByteCount(), path.ByteCount() - mount.ByteCount());
    return out.TryAssign(content).IsOk() && out.TryAppend(relative).IsOk();
}

bool AssetBrowserView::CanShowFolderInExplorer(uint32 folder) const noexcept {
    String disk(allocator_);
    if (!FolderDiskPath(folder, disk)) {
        return false;
    }

    // 디스크에 없는 폴더(아직 만들지 않은 임시 폴더 등)는 꺼진다.
    bool exists = false;
    const platform::FileStatus checked =
        platform::PhysicalFileSystem().DirectoryExists(disk.Data(), disk.ByteCount(), exists);
    return checked && exists;
}

void AssetBrowserView::ShowFolderInExplorer(uint32 folder) noexcept {
    String disk(allocator_);
    if (!FolderDiskPath(folder, disk)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser folder {Folder} has no disk folder",
                     folder);
        return;
    }

    const platform::FileStatus revealed =
        platform::RevealInFileManager(disk.Data(), disk.ByteCount());
    if (!revealed) {
        Log::Warning(LogAssetBrowser, "{Path} could not be shown in the file manager ({Error})",
                     disk.View(), ErrorCodeName(FileErrorCode(revealed)));
    }
}

void AssetBrowserView::CopyFolderPaths() noexcept {
    Array<uint32> folders(allocator_);
    String text(allocator_);
    if (!MenuFolders(folders)) {
        return;
    }

    for (usize at = 0; at < folders.Size(); ++at) {
        if ((at != 0 && !text.TryAppend(FolderPathLineBreak)) ||
            !text.TryAppend(model_.Folder(folders[at])->path.View())) {
            Log::Warning(LogAssetBrowser, "The Asset Browser could not copy the folder paths");
            return;
        }
    }

    if (auto written = platform::WriteClipboardText(text.View()); !written) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not copy the folder paths ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

bool AssetBrowserView::CanSaveFolders(Span<const uint32> folders) const noexcept {
    // 이동·이름 바꾸기·삭제가 도는 동안은 끈다(Delete와 같다 — 끝난 뒤 색인 경로로 다시 본다).
    if (saving_ == nullptr || folders.IsEmpty() || (actions_ && actions_->IsBusy())) {
        return false;
    }

    Array<StringView> paths(allocator_);
    if (!paths.TryReserve(folders.Size())) {
        // 눌러도 저장할 목록을 만들 수 없으므로 끈다.
        Log::Warning(LogAssetBrowser, "The Asset Browser could not list the folders to save; Save "
                                      "All is disabled");
        return false;
    }

    for (const uint32 folder : folders) {
        const AssetBrowserFolder* found = model_.Folder(folder);
        if (found == nullptr || found->pending) {
            return false;
        }

        (void)paths.TryPushBack(found->path.View());
    }

    return saving_->HasDirtyUnder(paths.View());
}

void AssetBrowserView::SaveFolders(Span<const uint32> folders) noexcept {
    // 부르는 쪽이 RebuildIfStale 뒤에 번호를 정했다.
    if (!CanSaveFolders(folders)) {
        return;
    }

    Array<StringView> paths(allocator_);
    if (!paths.TryReserve(folders.Size())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not list the folders to save");
        return;
    }

    for (const uint32 folder : folders) {
        const AssetBrowserFolder* found = model_.Folder(folder);
        if (found == nullptr || found->pending) {
            Log::Warning(LogAssetBrowser, "The folder {Folder} to save is no longer listed",
                         folder);
            return;
        }

        (void)paths.TryPushBack(found->path.View());
    }

    // 실패는 서비스가 대화상자로 알린다.
    (void)saving_->SaveUnder(paths.View());
}

bool AssetBrowserView::AreFoldersModifiable(Span<const uint32> folders) const noexcept {
    for (const uint32 folder : folders) {
        const AssetBrowserFolder* found = model_.Folder(folder);
        if (found == nullptr || !found->IsWritable()) {
            return false;
        }
    }

    return true;
}

bool AssetBrowserView::CanDeleteFolders(Span<const uint32> folders) const noexcept {
    if (folders.IsEmpty() || !actions_ || actions_->IsBusy() || createKey_ != 0 ||
        folderCreateKey_ != 0) {
        return false;
    }

    // 마운트 뿌리·임시 폴더·엔진 콘텐츠는 지우지 않는다(36.3절 12).
    for (const uint32 folder : folders) {
        const AssetBrowserFolder* found = model_.Folder(folder);
        if (found == nullptr || found->pending || found->parent == AssetBrowserNoFolder ||
            !found->IsWritable()) {
            return false;
        }
    }

    return true;
}

void AssetBrowserView::DeleteFolders(Span<const uint32> folders) noexcept {
    // 부르는 쪽이 RebuildIfStale 뒤에 번호를 정했다(여기서 다시 지으면 번호가 다른 폴더를
    // 가리킨다).
    if (!CanDeleteFolders(folders)) {
        return;
    }

    Array<StringView> paths(allocator_);
    if (!paths.TryReserve(folders.Size())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not list the folders to delete");
        return;
    }

    for (const uint32 folder : folders) {
        (void)paths.TryPushBack(model_.Folder(folder)->path.View());
    }

    if (auto started = actions_->DeleteFolders(
            paths.View(),
            AssetBrowserActions::DoneCallback::CreateRaw(this, &AssetBrowserView::OnActionDone));
        !started) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not start to delete the folders ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

bool AssetBrowserView::CanDeleteFocused() const noexcept {
    if (pointerInTree_) {
        const uint32 current = CurrentFolder();
        return CanDeleteFolders(Span<const uint32>(&current, 1));
    }

    Array<uint32> folders(allocator_);
    if (SelectedFolders(folders)) {
        return CanDeleteFolders(folders.View());
    }

    return MenuState().remove;
}

void AssetBrowserView::DeleteFocused() noexcept {
    // 폴더 번호를 정하기 전에 다시 짓는다(지금 폴더·고른 카드는 키로 남는다).
    RebuildIfStale();
    if (pointerInTree_) {
        const uint32 current = CurrentFolder();
        DeleteFolders(Span<const uint32>(&current, 1));
        return;
    }

    Array<uint32> folders(allocator_);
    if (SelectedFolders(folders)) {
        DeleteFolders(folders.View());
        return;
    }

    DeleteSelection();
}

Result<void> AssetBrowserView::MenuFolderAssets(Array<AssetId>& out) noexcept {
    Array<uint32> folders(allocator_);
    if (!MenuFolders(folders)) {
        return Result<void>::Success();
    }

    const AssetIndex& index = session_.Service().Index();
    for (usize at = 0; at < model_.ItemCount(); ++at) {
        const AssetBrowserItem& item = model_.ItemAt(at);
        if (item.pending) {
            continue;
        }

        // 폴더 아래(하위 폴더 포함)인지는 경로 앞부분으로 본다(`<폴더>/`).
        bool below = false;
        const StringView path = item.path.View();
        for (const uint32 folder : folders) {
            const StringView prefix = model_.Folder(folder)->path.View();
            below = below || (path.ByteCount() > prefix.ByteCount() && path.StartsWith(prefix) &&
                              path.Data()[prefix.ByteCount()] == '/');
        }

        if (!below) {
            continue;
        }

        auto parsed = ParseLogicalPath(allocator_, path);
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        auto found = index.FindByPath(parsed.Value());
        if (!found) {
            // 모델이 색인보다 뒤졌다(사라진 에셋) — 뺀다.
            continue;
        }

        if (auto pushed = out.TryPushBack(found.Value()->id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool AssetBrowserView::CanShowFolderReferences() noexcept {
    if (browsing_ == nullptr || !browsing_->CanShowReferences()) {
        return false;
    }

    Array<AssetId> assets(allocator_);
    return MenuFolderAssets(assets).IsOk() && !assets.IsEmpty();
}

void AssetBrowserView::ShowFolderReferences() noexcept {
    Array<AssetId> assets(allocator_);
    if (browsing_ == nullptr) {
        return;
    }

    if (auto listed = MenuFolderAssets(assets); !listed || assets.IsEmpty()) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser folder references have no assets to show ({Error})",
                     ErrorCodeName(listed ? ErrorCode::NotFound : listed.Error()));
        return;
    }

    if (auto shown = browsing_->ShowReferences(assets.View()); !shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the references of the folders ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool AssetBrowserView::CheckFolderTree(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    const uint32 game = model_.FindFolderByPath(GameMount);
    if (!expect(game != AssetBrowserNoFolder && actions_ && folders_ && contextMenu_,
                "the /Game folder, the folder tree and the menu are there")) {
        return passed;
    }

    const uint64 gameKey = model_.Folder(game)->viewKey;
    // 마운트 뿌리는 이름을 바꾸지 않고, All에는 새 폴더가 없다.
    expect(!CanRenameFolder(game), "the /Game root cannot be renamed");
    expect(!CanCreateFolderAt(AssetBrowserAllViewKey), "New Folder is disabled for All");

    // 트리에서 연 폴더 메뉴가 만들어지고 캡처된다(36.4절).
    Navigate(game, true);
    menuFromTree_ = true;
    menuKey_ = gameKey;
    menuUser_ = 0;
    expect(MakeContextMenu().IsOk(), "the folder menu is built from the tree");
    if (context.capture.IsBound()) {
        dropMenu_ = false;
        expect(contextMenu_->OpenAt(FolderMenuCaptureOffset, 0, ui::FocusCause::Pointer).IsOk(),
               "the folder menu opens");
        expect(context.capture.Execute(FolderMenuCaptureFileName),
               "the Asset Browser folder menu is captured");
        contextMenu_->Close();
    }

    menuFromTree_ = false;
    menuKey_ = 0;

    String first(allocator_);
    String made(allocator_);
    String renamed(allocator_);
    const bool built = first.TryAppend(GameMount).IsOk() && first.TryAppend("/").IsOk() &&
                       made.TryAssign(first.View()).IsOk() &&
                       renamed.TryAssign(first.View()).IsOk() &&
                       first.TryAppend(AssetBrowserNewFolderName).IsOk() &&
                       made.TryAppend(SelfTestTreeFolderName).IsOk() &&
                       renamed.TryAppend(SelfTestTreeRenamedName).IsOk();
    if (!expect(built, "the tree folder paths are built")) {
        return passed;
    }

    // 이미 있는 /Game/NewFolder(자산 보기 검사가 만든 것) 다음 이름이다 — 이름은 모델이 고른다.
    const AssetOperationHistory& history = session_.History();
    const usize undoCount = history.UndoCount();
    CreateFolderAt(gameKey, true, 0);
    const uint64 pending = folderCreateKey_;
    const uint32 pendingFolder = model_.FindFolderByViewKey(pending);
    String pendingPath(allocator_);
    const bool listed = pendingFolder != AssetBrowserNoFolder &&
                        model_.Folder(pendingFolder)->pending &&
                        pendingPath.TryAssign(model_.Folder(pendingFolder)->path.View()).IsOk();
    bool shownPending = false;
    for (const uint64 key : shown_) {
        shownPending = shownPending || key == pending;
    }

    expect(pending != 0 && listed && folderCreateInTree_ && folders_->IsSelected(pending) &&
               !shownPending && treePendingKey_ == pending && treePendingRename_,
           "a tree New Folder adds a selected temporary tree row and starts naming it");
    expect(CurrentFolder() == game, "the temporary folder is not opened");
    ArrangePendingForSelfTest();
    AssetBrowserFolderRow* row = FolderRowFor(pending);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(),
               "the temporary tree row is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(pending, AssetBrowserNewFolderName, ui::TextCommitReason::Cleared);
    }

    expect(folderCreateKey_ == 0 &&
               model_.FindFolderByPath(pendingPath.View()) == AssetBrowserNoFolder &&
               history.UndoCount() == undoCount,
           "Escape discards the temporary tree folder and makes nothing");

    // Enter: 그 이름으로 만들고 그 폴더로 간다(기록 없음 — UE와 같다).
    CreateFolderAt(gameKey, true, 0);
    const uint64 second = folderCreateKey_;
    ArrangePendingForSelfTest();
    row = FolderRowFor(second);
    editor = row ? row->NameEditor() : nullptr;
    if (expect(second != 0 && editor != nullptr && editor->IsInEditMode(),
               "the second temporary tree row is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(second, SelfTestTreeFolderName, ui::TextCommitReason::Enter);
    }

    const uint32 created = model_.FindFolderByPath(made.View());
    expect(folderCreateKey_ == 0 && created != AssetBrowserNoFolder &&
               !model_.Folder(created)->pending && CurrentFolder() == created &&
               history.UndoCount() == undoCount,
           "Enter creates the tree folder with the typed name and opens it");
    if (created == AssetBrowserNoFolder) {
        return passed;
    }

    // 트리 이름 바꾸기: 행 편집 → 이동 기록 하나 → 바뀐 폴더로 간다 → Undo로 되돌린다.
    expect(CanRenameFolder(created), "the created folder can be renamed from the tree");
    BeginFolderRename(created, 0);
    const uint64 createdKey = model_.Folder(created)->viewKey;
    expect(treePendingKey_ == createdKey && treeRenameKey_ == createdKey,
           "Rename opens name editing on the tree row");
    ArrangePendingForSelfTest();
    row = FolderRowFor(createdKey);
    editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(), "the tree row is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(createdKey, SelfTestTreeRenamedName, ui::TextCommitReason::Enter);
    }

    const uint32 moved = model_.FindFolderByPath(renamed.View());
    expect(moved != AssetBrowserNoFolder && CurrentFolder() == moved &&
               model_.FindFolderByPath(made.View()) == AssetBrowserNoFolder &&
               history.UndoCount() == undoCount + 1,
           "committing a tree rename moves the folder and opens it");
    uint32 finished = 0;
    expect(
        actions_->Undo(AssetBrowserActions::DoneCallback::CreateLambda(
                           [&finished](const AssetBrowserActionResult&) noexcept { ++finished; }))
                .IsOk() &&
            finished == 1 && !actions_->IsBusy(),
        "Undo reverts the tree rename");
    RebuildIfStale();
    expect(model_.FindFolderByPath(made.View()) != AssetBrowserNoFolder &&
               model_.FindFolderByPath(renamed.View()) == AssetBrowserNoFolder,
           "the undone tree rename restores the folder name");

    // 트리 Delete(36.3절 12): 마운트 뿌리는 꺼지고, 빈 폴더는 묻지 않고 지워져 남은 조상으로 간다.
    // Undo가 되살린다.
    expect(!CanDeleteFolders(Span<const uint32>(&game, 1)), "the /Game root cannot be deleted");
    // Save All(36.3절 13): 바뀐 것이 없는 새 폴더에서는 꺼지고, `/Engine`은 쓸 수 없는 폴더다.
    const uint32 savable = model_.FindFolderByPath(made.View());
    expect(saving_ == nullptr || savable == AssetBrowserNoFolder ||
               !CanSaveFolders(Span<const uint32>(&savable, 1)),
           "Save All is disabled for a folder with nothing modified");
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    expect(engine == AssetBrowserNoFolder || !AreFoldersModifiable(Span<const uint32>(&engine, 1)),
           "the /Engine folder has no Save All or Delete");
    const uint32 target = model_.FindFolderByPath(made.View());
    if (target == AssetBrowserNoFolder) {
        return passed;
    }

    Navigate(target, true);
    menuFromTree_ = true;
    menuKey_ = model_.Folder(target)->viewKey;
    expect(MakeContextMenu().IsOk(), "the folder menu is built for a deletable folder");
    if (context.capture.IsBound()) {
        dropMenu_ = false;
        expect(contextMenu_->OpenAt(FolderMenuCaptureOffset, 0, ui::FocusCause::Pointer).IsOk(),
               "the deletable folder menu opens");
        expect(context.capture.Execute(FolderDeleteMenuCaptureFileName),
               "the Asset Browser deletable folder menu is captured");
        contextMenu_->Close();
    }

    menuFromTree_ = false;
    menuKey_ = 0;
    const bool pointerInTree = pointerInTree_;
    pointerInTree_ = true;
    const usize deleteUndoCount = history.UndoCount();
    expect(CanDeleteFocused(), "Delete is enabled for the current tree folder");
    DeleteFocused();
    pointerInTree_ = pointerInTree;
    RebuildIfStale();
    expect(!actions_->IsBusy() && model_.FindFolderByPath(made.View()) == AssetBrowserNoFolder &&
               CurrentFolder() == game && history.UndoCount() == deleteUndoCount + 1,
           "Delete removes the empty tree folder without asking and opens its parent");
    finished = 0;
    expect(
        actions_->Undo(AssetBrowserActions::DoneCallback::CreateLambda(
                           [&finished](const AssetBrowserActionResult&) noexcept { ++finished; }))
                .IsOk() &&
            finished == 1 && !actions_->IsBusy(),
        "Undo reverts the folder delete");
    RebuildIfStale();
    expect(model_.FindFolderByPath(made.View()) != AssetBrowserNoFolder,
           "the undone folder delete restores the folder");
    Navigate(game, true);
    return passed;
}

} // namespace rocks::editor
