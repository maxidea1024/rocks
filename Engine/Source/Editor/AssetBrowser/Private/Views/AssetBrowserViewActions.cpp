#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"
#include "../Model/AssetBrowserAssetLookup.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetBrowserTexts.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetReferenceText.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Asset Browser 본체의 조작 부분이다(Docs/Design/RocksStrata 22.5절 ST8a5b 2·3·4·5·7·8): 단축키,
// 문맥 메뉴, 이름 편집, 동작 뒤 갱신·고르기, 배치 끝 대기 동작, self-test 조작 검사.
namespace rocks::editor {

namespace {

// 배치되지 않은 본체를 self-test가 배치할 크기다(행이 생기게).
constexpr Vec2 SelfTestArrangeSize{960, 640};

// Copy Reference 줄 사이 구분이다(UE처럼 에셋마다 한 줄).
constexpr StringView AssetReferenceLineBreak = "\n";

// 찾아가기가 켠 설정 알림이다(UE SContentBrowser::PrepareToSyncItems AssetRequiresFilterChanges —
// 에셋 하나·여럿).
constexpr TextLiteral ContentShownOneText =
    Loc("AssetBrowser.Sync.ContentShownOne",
        "To show this asset, the following setting has been changed for the active Asset "
        "Browser:\n    {Setting}");
constexpr TextLiteral ContentShownManyText =
    Loc("AssetBrowser.Sync.ContentShownMany",
        "To show these assets, the following setting has been changed for the active Asset "
        "Browser:\n    {Setting}");
constexpr TextLiteral ContentsShownOneText =
    Loc("AssetBrowser.Sync.ContentsShownOne",
        "To show this asset, the following settings have been changed for the active Asset "
        "Browser:\n    {First}\n    {Second}");
constexpr TextLiteral ContentsShownManyText =
    Loc("AssetBrowser.Sync.ContentsShownMany",
        "To show these assets, the following settings have been changed for the active Asset "
        "Browser:\n    {First}\n    {Second}");

// 동작을 시작하지 못한 이유를 경고한다(진행 중 Busy 포함 — 조용히 버리지 않는다).
void WarnStart(const Result<void>& started, StringView action) noexcept {
    if (!started) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start to {Action} ({Error})",
                     action, ErrorCodeName(started.Error()));
    }
}

} // namespace

Result<void> AssetBrowserView::BuildActions() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    auto prompter =
        SharedPtr<AssetBrowserDialogPrompter>::TryMake(allocator_, allocator_, shaper_, *this);
    if (!menu || !prompter) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto actions = SharedPtr<AssetBrowserActions>::TryMake(allocator_, allocator_, session_,
                                                           *prompter.Value());
    auto dialog =
        SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, session_.Importers(), types_);
    if (!actions || !dialog) {
        return Result<void>::Failure(!actions ? actions.Error() : dialog.Error());
    }

    dialog.Value()->SetOnPicked(
        ImportFileDialog::PickedCallback::CreateRaw(this, &AssetBrowserView::OnFilesPicked));

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AssetBrowserView::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = menu.Value();
    prompter_ = prompter.Value();
    actions_ = actions.Value();
    importDialog_ = dialog.Value();
    // 자산 보기 행 끌기다(22.5절 ST8a5c 1 — 두 보기 모두).
    ui::ListView* views[] = {tiles_.Get(), list_.Get()};
    for (ui::ListView* view : views) {
        if (view) {
            view->SetOnRowDragDetected(
                ui::ListView::RowDragHandler::CreateRaw(this, &AssetBrowserView::BeginAssetDrag));
        }
    }

    return Result<void>::Success();
}

AssetBrowserMenuState AssetBrowserView::MenuState() const noexcept {
    const ui::ListView* view = AssetView();
    if (!view || !actions_ || actions_->IsBusy() || view->SelectedKeys().IsEmpty()) {
        return {};
    }

    const Span<const uint64> keys = view->SelectedKeys();
    bool assets = true;
    for (const uint64 key : keys) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        // 이름 짓는 중인 새 에셋 임시 항목은 아직 없는 에셋이다(조작 없음).
        if (!entry.IsValid() || IsPendingCreate(key) || IsPendingFolder(key)) {
            return {};
        }

        assets = assets && !entry.folder;
    }

    // 에셋 메뉴 상태다: 폴더 복제는 없고(STD48), 폴더 삭제는 폴더 메뉴·DeleteFocused가 맡는다(36장
    // STD185 — 에셋과 폴더를 섞어 고르면 꺼진다). 마운트 뿌리 카드는 이름을 바꾸지 않는다.
    AssetBrowserMenuState state{.rename = false, .duplicate = assets, .remove = assets};
    // 재임포트는 고른 에셋이 모두 소유 기록일 때다(23.5절 세부 4 — 색인 요약).
    state.reimport = assets && session_.CanImport();
    for (usize at = 0; state.reimport && at < keys.Size(); ++at) {
        state.reimport = IsImportOwned(PathOfKey(keys[at]));
    }

    state.reimportWithFile = state.reimport && keys.Size() == 1;
    if (assets && keys.Size() == 1) {
        const StringView path = PathOfKey(keys[0]);
        state.importInto =
            IsAssetBrowserWritablePath(session_.Layout(), path) && session_.CanImportInto(path);
    }

    if (keys.Size() == 1) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(keys[0]);
        state.rename = !entry.folder || model_.Folder(entry.index)->parent != AssetBrowserNoFolder;
    }

    return state;
}

StringView AssetBrowserView::PathOfKey(uint64 key) const noexcept {
    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        return StringView();
    }

    return entry.folder ? model_.Folder(entry.index)->path.View()
                        : model_.ItemAt(entry.index).path.View();
}

bool AssetBrowserView::SelectedAssetPaths(Array<StringView>& out) const noexcept {
    const ui::ListView* view = AssetView();
    if (!view || view->SelectedKeys().IsEmpty()) {
        return false;
    }

    // 보기 순서(정렬된 줄)대로 넘긴다 — 사람이 보는 차례와 같다.
    for (const uint64 key : shown_) {
        if (!view->IsSelected(key)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || entry.folder) {
            return false;
        }

        if (!out.TryPushBack(model_.ItemAt(entry.index).path.View())) {
            Log::Warning(LogAssetBrowser, "The Asset Browser selection could not be listed");
            return false;
        }
    }

    return !out.IsEmpty();
}

void AssetBrowserView::RebuildIfStale() noexcept {
    // 색인이나 종류 등록부(만들 수 있는 형식 칸·이름·아이콘·Filters)가 바뀌었으면 다시 짓는다.
    if (model_.Revision() != session_.Revision() ||
        (kinds_ != nullptr && kinds_->Revision() != kindsRevision_)) {
        Rebuild();
    }
}

void AssetBrowserView::BeginRename(uint32 user) noexcept {
    if (!MenuState().rename) {
        return;
    }

    RequestReveal(AssetView()->SelectedKeys()[0], true, user);
}

void AssetBrowserView::DuplicateSelection(uint32 user) noexcept {
    RebuildIfStale();
    Array<StringView> paths(allocator_);
    if (!MenuState().duplicate || !SelectedAssetPaths(paths)) {
        return;
    }

    actionUser_ = user;
    WarnStart(actions_->Duplicate(paths.View(), AssetBrowserActions::DoneCallback::CreateRaw(
                                                    this, &AssetBrowserView::OnActionDone)),
              "duplicate");
}

void AssetBrowserView::DeleteSelection() noexcept {
    RebuildIfStale();
    Array<StringView> paths(allocator_);
    if (!MenuState().remove || !SelectedAssetPaths(paths)) {
        return;
    }

    WarnStart(actions_->Delete(paths.View(), AssetBrowserActions::DoneCallback::CreateRaw(
                                                 this, &AssetBrowserView::OnActionDone)),
              "delete");
}

void AssetBrowserView::UndoChange() noexcept {
    if (actions_ && !actions_->IsBusy()) {
        WarnStart(actions_->Undo(AssetBrowserActions::DoneCallback::CreateRaw(
                      this, &AssetBrowserView::OnActionDone)),
                  "undo");
    }
}

void AssetBrowserView::RedoChange() noexcept {
    if (actions_ && !actions_->IsBusy()) {
        WarnStart(actions_->Redo(AssetBrowserActions::DoneCallback::CreateRaw(
                      this, &AssetBrowserView::OnActionDone)),
                  "redo");
    }
}

bool AssetBrowserView::ValidateName(uint64 key, StringView name, Text& error) const noexcept {
    return AssetBrowserActions::ValidateName(allocator_, model_, PathOfKey(key), name, error);
}

void AssetBrowserView::CommitRename(uint64 key, StringView name,
                                    ui::TextCommitReason reason) noexcept {
    // 새 에셋 임시 항목은 Enter면 만들고 Esc·초점 잃음이면 버린다(33.12절 5). 배치 중 Enter는
    // 이름 바꾸기와 같이 배치 끝으로 미룬다. 배치 중 초점 잃음은 행 회수가 뺏은 것이라 버리지 않고
    // 배치 끝에서 이름 편집을 다시 연다.
    if (IsPendingCreate(key)) {
        if (arranging_) {
            if (reason != ui::TextCommitReason::Enter) {
                reopenCreate_ = true;
                return;
            }

            if (!commitName_.TryAssign(name)) {
                Log::Warning(LogAssetBrowser, "The Asset Browser could not keep the new asset "
                                              "name during layout; naming continues");
                commitName_.Clear();
                reopenCreate_ = true;
                return;
            }

            commitKey_ = key;
            return;
        }

        FinishCreateAsset(name, reason == ui::TextCommitReason::Enter);
        return;
    }

    // 새 폴더 임시 항목도 같은 규칙이다(36장 STD183 — Enter만 만든다).
    if (IsPendingFolder(key)) {
        if (arranging_) {
            if (reason != ui::TextCommitReason::Enter) {
                reopenFolder_ = true;
                return;
            }

            if (!commitName_.TryAssign(name)) {
                Log::Warning(LogAssetBrowser, "The Asset Browser could not keep the new folder "
                                              "name during layout; naming continues");
                commitName_.Clear();
                reopenFolder_ = true;
                return;
            }

            commitKey_ = key;
            return;
        }

        FinishCreateFolder(name, reason == ui::TextCommitReason::Enter);
        return;
    }

    // 트리에서 연 이름 바꾸기는 끝나면 바뀐 폴더로 간다(UE SPathView 이름 바꾸기 뒤 고름).
    const bool fromTree = key != 0 && key == treeRenameKey_;
    treeRenameKey_ = 0;
    if (reason == ui::TextCommitReason::Cleared) {
        return;
    }

    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        Log::Warning(LogAssetBrowser, "The renamed Asset Browser row {Key} is not in the model",
                     key);
        return;
    }

    // 이름이 같으면 아무것도 하지 않는다(대소문자만 바꾸기는 이동이다).
    const StringView current =
        entry.folder ? model_.Folder(entry.index)->Name() : model_.ItemAt(entry.index).Name();
    if (name == current) {
        return;
    }

    renameNavigate_ = fromTree && entry.folder;

    // 목록 배치 중 행 회수가 편집기 초점을 뺏어 확정하면 배치 끝으로 미룬다(배치 안에서 모델을
    // 다시 만들면 목록이 미룬 Refresh가 보이기 요청을 지운다 — ST8a5b 리뷰 권장 2).
    if (arranging_) {
        if (!commitName_.TryAssign(name)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not keep the name committed during layout; the "
                         "rename of row {Key} is dropped",
                         key);
            return;
        }

        commitKey_ = key;
        return;
    }

    StartRename(key, name);
}

void AssetBrowserView::StartRename(uint64 key, StringView name) noexcept {
    if (!actions_) {
        return;
    }

    actionUser_ = 0;
    const Result<void> started = actions_->Rename(
        PathOfKey(key), name,
        AssetBrowserActions::DoneCallback::CreateRaw(this, &AssetBrowserView::OnActionDone));
    if (!started) {
        renameNavigate_ = false;
    }

    WarnStart(started, "rename");
}

void AssetBrowserView::OnActionDone(const AssetBrowserActionResult& result) noexcept {
    // 알림을 기다리지 않고 바로 다시 만든다(같은 revision 알림은 건너뛴다 — 22.5절 ST8a5b 7).
    if (result.changed) {
        Rebuild();
    }

    // 트리에서 바꾼 폴더 이름이면 바뀐 폴더로 간다(36장 36.3절 1).
    const bool navigate = renameNavigate_;
    renameNavigate_ = false;
    if (navigate && !result.select.IsEmpty()) {
        const uint32 folder = model_.FindFolderByPath(result.select[0].View());
        if (folder == AssetBrowserNoFolder) {
            Log::Warning(LogAssetBrowser, "The renamed folder '{Path}' is not in the Asset Browser",
                         result.select[0].View());
        } else {
            Navigate(folder, true);
        }

        return;
    }

    ui::ListView* view = AssetView();
    if (result.select.IsEmpty() || !view) {
        return;
    }

    // 지금 보기에 없는 경로(다른 폴더·걸러짐)는 고르지 않는다(그 폴더로 가지 않는다).
    view->ClearSelection();
    uint64 first = 0;
    for (const String& path : result.select) {
        const uint64 key = model_.FindViewKeyByPath(path.View());
        if (key == 0 || !view->FindIndex(key)) {
            continue;
        }

        if (auto selected = view->SetItemSelection(key, true); !selected) {
            Log::Warning(LogAssetBrowser, "The Asset Browser could not select '{Path}' ({Error})",
                         path.View(), ErrorCodeName(selected.Error()));
            continue;
        }

        first = first == 0 ? key : first;
    }

    UpdateFooter();
    if (first != 0) {
        RequestReveal(first, result.renameFirst, actionUser_);
    }
}

void AssetBrowserView::RequestReveal(uint64 key, bool rename, uint32 user) noexcept {
    ui::ListView* view = AssetView();
    auto index = view ? view->FindIndex(key) : Result<uint32>::Failure(ErrorCode::NotReady);
    if (!index) {
        Log::Warning(LogAssetBrowser,
                     "Asset Browser item {Key} is not shown and cannot be revealed", key);
        return;
    }

    view->SetScrollIntoViewAlignment(ui::ScrollIntoViewAlignment::Nearest);
    if (auto scrolled = view->ScrollIndexIntoView(index.Value()); !scrolled) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not scroll to item {Key} ({Error})",
                     key, ErrorCodeName(scrolled.Error()));
    }

    // 행은 다음 배치에서 생긴다 — 본체 Arrange 끝에서 마친다(타이머 없음).
    pendingKey_ = key;
    pendingRename_ = rename;
    pendingUser_ = user;
    pendingArranges_ = 0;
    InvalidateLayout();
}

void AssetBrowserView::RunPending() noexcept {
    if (pendingKey_ == 0) {
        return;
    }

    const ui::ListView* view = AssetView();
    AssetBrowserAssetRow* row =
        view && !view->IsRefreshPending() ? AssetRowFor(pendingKey_) : nullptr;
    if (row) {
        const bool rename = pendingRename_;
        pendingKey_ = 0;
        if (rename) {
            row->BeginEditing(pendingUser_);
        }

        return;
    }

    if (++pendingArranges_ > AssetBrowserRevealMaxArranges) {
        Log::Warning(LogAssetBrowser,
                     "Asset Browser item {Key} got no row to reveal after {Count} "
                     "layouts",
                     pendingKey_, AssetBrowserRevealMaxArranges);
        pendingKey_ = 0;
        return;
    }

    InvalidateLayout();
}

AssetBrowserAssetRow* AssetBrowserView::AssetRowFor(uint64 key) const noexcept {
    const ui::ListView* view = AssetView();
    if (!view) {
        return nullptr;
    }

    for (usize at = 0; at < view->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AssetBrowserAssetRow>(view->ChildAt(at));
        if (row && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 AssetBrowserView::AssetKeyAt(Vec2 window) const noexcept {
    const ui::ListView* view = AssetView();
    if (!view) {
        return 0;
    }

    for (usize at = 0; at < view->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AssetBrowserAssetRow>(view->ChildAt(at));
        if (row && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return 0;
}

Result<void> AssetBrowserView::ShowInFolder(Span<const uint64> keys) noexcept {
    if (keys.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 항목이 든 폴더다(폴더 카드는 부모 폴더 — 모델에 없으면 AssetBrowserNoFolder).
    const auto folderOf = [this](uint64 key) noexcept {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid()) {
            return AssetBrowserNoFolder;
        }

        return entry.folder ? model_.Folder(entry.index)->parent
                            : model_.ItemAt(entry.index).folder;
    };
    const uint64 key = keys[0];
    if (!model_.FindEntryByViewKey(key).IsValid()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 검색을 비우고 그 폴더로 간다(UE SyncToItems — 숨기는 형식 필터도 끈다). 다른 폴더의 항목은
    // 이 폴더 목록에 없어 고르지 않는다(36장 36.6절 31).
    const uint32 folder = folderOf(key);
    usize sameFolder = 0;
    for (const uint64 shown : keys) {
        sameFolder += folderOf(shown) == folder ? 1 : 0;
    }

    // 엔진·플러그인 콘텐츠를 숨긴 채면 켜고 알린다(UE SContentBrowser::PrepareToSyncItems — 가린
    // 설정을 켜고 바뀐 설정을 알림으로 보인다). 고를 항목은 모두 그 폴더에 든다.
    const AssetBrowserFolder* target =
        folder != AssetBrowserNoFolder ? model_.Folder(folder) : nullptr;
    const bool engine = target != nullptr && target->engineOwned && !showEngine_;
    const bool plugins = target != nullptr && target->plugin && !showPlugins_;
    if (engine || plugins) {
        SetShownContent(showEngine_ || engine, showPlugins_ || plugins);
        NotifyContentShown(sameFolder, engine, plugins);
    }

    query_.Clear();
    if (auto cleared = search_->SetText(StringView()); !cleared) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not clear the search ({Error})",
                     ErrorCodeName(cleared.Error()));
    }

    Navigate(folder, true);
    ui::ListView* view = AssetView();
    // 그 폴더의 항목 중 하나라도 형식 필터에 가려졌으면 필터를 푼다(UE
    // DisableFiltersThatHideItems는 항목 전부를 본다).
    const auto hidden = [&]() noexcept {
        for (const uint64 shown : keys) {
            if (folderOf(shown) == folder && !view->FindIndex(shown)) {
                return true;
            }
        }

        return false;
    };
    if (!typeFilter_.IsEmpty() && hidden()) {
        typeFilter_.Clear();
        RefreshAssets(false);
    }

    // 찾아간 항목만 고른다(UE SyncToItems — 같은 폴더에 남은 이전 선택을 지운다). 하나를 고르지
    // 못해도 나머지를 고르고 꼬리말·보이기는 늘 한다.
    view->ClearSelection();
    Result<void> outcome = Result<void>::Success();
    for (const uint64 shown : keys) {
        if (folderOf(shown) != folder) {
            continue;
        }

        if (!view->FindIndex(shown)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser item {Key} is not listed in its folder after the "
                         "filters were cleared",
                         shown);
            outcome = Result<void>::Failure(ErrorCode::NotFound);
            continue;
        }

        if (auto selected = view->SetItemSelection(shown, true); !selected) {
            Log::Warning(LogAssetBrowser, "The Asset Browser could not select item {Key} ({Error})",
                         shown, ErrorCodeName(selected.Error()));
            outcome = Result<void>::Failure(selected.Error());
        }
    }

    UpdateFooter();
    RequestReveal(key, false, 0);
    return outcome;
}

void AssetBrowserView::NotifyContentShown(usize count, bool engine, bool plugins) noexcept {
    if (notifications_ == nullptr) {
        Log::Info(LogAssetBrowser,
                  "Show Engine Content ({Engine}) and Show Plugin Content ({Plugins}) were turned "
                  "on to show {Count} Asset Browser items",
                  engine, plugins, count);
        return;
    }

    ui::NotificationInfo info(allocator_);
    if (engine && plugins) {
        info.text = Text::Format(count == 1 ? ContentsShownOneText : ContentsShownManyText,
                                 {{"First", Text(AssetBrowserShowEngineText)},
                                  {"Second", Text(AssetBrowserShowPluginText)}});
    } else {
        info.text = Text::Format(
            count == 1 ? ContentShownOneText : ContentShownManyText,
            {{"Setting", Text(engine ? AssetBrowserShowEngineText : AssetBrowserShowPluginText)}});
    }

    if (auto added = notifications_->Add(Move(info)); !added) {
        Log::Warning(LogAssetBrowser,
                     "The changed content setting notification could not be shown ({Error}); Show "
                     "Engine Content ({Engine}) and Show Plugin Content ({Plugins}) were turned on "
                     "to show {Count} Asset Browser items",
                     ErrorCodeName(added.Error()), engine, plugins, count);
    }
}

bool AssetBrowserView::SelectionKindMenu(String& out) const noexcept {
    const ui::ListView* view = AssetView();
    if (kinds_ == nullptr || menus_ == nullptr || !view || view->SelectedKeys().IsEmpty()) {
        return false;
    }

    Array<TypeId> types(allocator_);
    for (const uint64 key : view->SelectedKeys()) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || entry.folder) {
            return false;
        }

        if (!types.TryPushBack(model_.Type(model_.ItemAt(entry.index).type).id)) {
            Log::Warning(LogAssetBrowser, "The Asset Browser selection types could not be listed");
            return false;
        }
    }

    const TypeId common = kinds_->CommonKindType(Span<const TypeId>(types.Data(), types.Size()));
    if (common == TypeId{}) {
        return false;
    }

    if (auto named = kinds_->MenuName(common, out); !named) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not name the asset kind menu ({Error}); it shows "
                     "the item menu",
                     ErrorCodeName(named.Error()));
        return false;
    }

    if (!menus_->IsRegistered(out.View())) {
        Log::Warning(LogAssetBrowser,
                     "The asset kind menu {Menu} is not registered; the Asset Browser shows the "
                     "item menu",
                     out.View());
        return false;
    }

    return true;
}

bool AssetBrowserView::SelectionReferenceText(String& out) const noexcept {
    const ui::ListView* view = AssetView();
    if (!view) {
        return false;
    }

    out.Clear();
    bool any = false;
    for (const uint64 key : shown_) {
        if (!view->IsSelected(key)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || entry.folder) {
            continue;
        }

        const AssetBrowserItem& item = model_.ItemAt(entry.index);
        Result<void> written =
            any ? out.TryAppend(AssetReferenceLineBreak) : Result<void>::Success();
        if (written) {
            written =
                FormatAssetReference(model_.Type(item.type).name.View(), item.path.View(), out);
        }

        if (!written) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not format the reference of '{Path}' ({Error})",
                         item.path.View(), ErrorCodeName(written.Error()));
            return false;
        }

        any = true;
    }

    return any;
}

void AssetBrowserView::CopyReferences() noexcept {
    String text(allocator_);
    if (!SelectionReferenceText(text)) {
        return;
    }

    WriteClipboard(text.View());
}

Result<void> AssetBrowserView::OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept {
    menuFromTree_ = false;
    dropMenu_ = false;
    menuKey_ = key;
    menuUser_ = user;
    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

Result<void> AssetBrowserView::BuildCommands() noexcept {
    if (auto browser = BuildBrowserCommands(); !browser) {
        return browser;
    }

    const ui::CommandSet* generic =
        shellCommands_ != nullptr ? shellCommands_->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 목록 없이 간다 — 편집 키가 빠지고 메뉴 단축키 표시가 빈다(26.5절 4).
        Log::Warning(LogAssetBrowser, "The Asset Browser has no Generic command set; its edit "
                                      "shortcuts are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic,
                                                    shellCommands_->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // Rename·Duplicate·Delete는 메뉴와 같은 뷰 상태로 켜진다. Undo·Redo는 동작 객체가 있으면 늘
    // 켜진다 — 에셋 기록이 비어도 키를 먹어 레벨 기록부(창 목록)로 넘기지 않는다(26.5절 4).
    AssetBrowserView* self = this;
    struct Mapping {
        Guid id;
        ui::CommandAction action;
    };
    Mapping mappings[] = {
        {.id = GenericRenameCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->RenameFocused(self->CommandUser()); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanRenameFocused(); })}},
        {.id = GenericDuplicateCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->DuplicateSelection(self->CommandUser()); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->MenuState().duplicate; })}},
        {.id = GenericDeleteCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->DeleteFocused(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanDeleteFocused(); })}},
        {.id = GenericCopyCommand,
         .action = {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                        if (self->SelectionIsFolders()) {
                            self->CopySelectionPaths();
                        } else {
                            self->CopyReferences();
                        }
                    }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->HasSelection(); })}},
        {.id = GenericUndoCommand,
         .action = {.execute =
                        Delegate<void()>::CreateLambda([self]() noexcept { self->UndoChange(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return static_cast<bool>(self->actions_); })}},
        {.id = GenericRedoCommand,
         .action = {.execute =
                        Delegate<void()>::CreateLambda([self]() noexcept { self->RedoChange(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return static_cast<bool>(self->actions_); })}}};
    for (Mapping& mapping : mappings) {
        if (auto mapped = list.Value()->Map(mapping.id, Move(mapping.action)); !mapped) {
            return mapped;
        }
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

Result<void> AssetBrowserView::BuildBrowserCommands() noexcept {
    const ui::CommandSet* set =
        shellCommands_ != nullptr ? shellCommands_->FindSet(AssetBrowserCommandSetName) : nullptr;
    if (set == nullptr) {
        // 모듈이 셋을 올리지 않은 실행(시험 셸)이다 — Reference Viewer·Preview Assets 키와 메뉴
        // 단축키 표시가 빈다.
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser has no {Set} command set; the Reference "
                     "Viewer and Preview Assets shortcuts are unavailable",
                     AssetBrowserCommandSetName);
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                    shellCommands_->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    AssetBrowserView* self = this;
    struct Mapping {
        Guid id;
        ui::CommandAction action;
    };
    Mapping mappings[] = {
        {.id = AssetBrowserReferenceViewerCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->ShowSelectionReferences(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanShowSelectionReferences(); })}},
        {.id = AssetBrowserPreviewAssetsCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->PreviewSelection(); }),
                    .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                        AssetId asset{};
                        return self->SelectedPreview(asset) != nullptr;
                    })}},
        {.id = AssetBrowserOpenCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->OpenSelection(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanOpenSelection(); })}},
        {.id = AssetBrowserNewFolderCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->CreateFolderAt(0, false, self->CommandUser()); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanCreateFolderAt(0); })}},
        {.id = AssetBrowserParentFolderCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->OpenParentFolder(); }),
                    .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                        return self->CurrentFolder() != AssetBrowserNoFolder;
                    })}},
        {.id = AssetBrowserSaveCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->SaveSelection(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanSaveSelection(); })}},
        {.id = AssetBrowserShowInFolderCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->ShowSelectionInFolder(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->HasSelection(); })}},
        {.id = AssetBrowserCopyPathCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->CopySelectionPaths(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->HasSelection(); })}}};
    for (Mapping& mapping : mappings) {
        if (auto mapped = list.Value()->Map(mapping.id, Move(mapping.action)); !mapped) {
            return mapped;
        }
    }

    browserCommands_ = Move(list.Value());
    return Result<void>::Success();
}

bool AssetBrowserView::CanShowSelectionReferences() noexcept {
    if (browsing_ == nullptr || !browsing_->CanShowReferences()) {
        return false;
    }

    Array<AssetId> assets(allocator_);
    return SelectedAssets(assets).IsOk() && !assets.IsEmpty();
}

void AssetBrowserView::ShowSelectionReferences() noexcept {
    Array<AssetId> assets(allocator_);
    if (browsing_ == nullptr || !SelectedAssets(assets) || assets.IsEmpty()) {
        return;
    }

    if (auto shown = browsing_->ShowReferences(assets.View()); !shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the references of the selection ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

AssetId AssetBrowserView::AssetIdOf(uint64 key) const noexcept {
    return FindAssetOfViewKey(model_, key);
}

const AssetPreview* AssetBrowserView::SelectedPreview(AssetId& asset) const noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr || kinds_ == nullptr) {
        return nullptr;
    }

    for (const uint64 key : shown_) {
        if (!view->IsSelected(key)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || entry.folder) {
            continue;
        }

        const AssetPreview* preview =
            kinds_->Preview(model_.Type(model_.ItemAt(entry.index).type).id);
        if (preview == nullptr) {
            continue;
        }

        asset = AssetIdOf(key);
        if (!asset.IsNull()) {
            return preview;
        }
    }

    return nullptr;
}

void AssetBrowserView::PreviewSelection() noexcept {
    AssetId asset{};
    if (const AssetPreview* preview = SelectedPreview(asset)) {
        preview->toggle.Execute(asset);
    }
}

uint32 AssetBrowserView::CommandUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

ui::KeyChord AssetBrowserView::ShortcutOf(Guid id) const noexcept {
    if (commands_ && commands_->Definitions().Find(id) != nullptr) {
        return CommandShortcut(*commands_, id);
    }

    return browserCommands_ ? CommandShortcut(*browserCommands_, id) : ui::KeyChord{};
}

ui::KeyReply AssetBrowserView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 범위 목록에 묻는다 — 바인딩이 키를 정하고(Mac Cmd도 Process가 받는다), 켜지지 않은 명령은
    // 키를 위로 넘긴다. 편집 중인 글자 상자가 먼저 받는다(UE SAssetView::OnKeyDown
    // ProcessCommandBindings, 26장 STD88).
    // Generic 다음에 Asset Browser 셋을 본다(33.14절 4).
    if (key.input.type == input::InputEventType::KeyDown &&
        ((commands_ && commands_->Process(key.chord, key.input.repeat)) ||
         (browserCommands_ && browserCommands_->Process(key.chord, key.input.repeat)))) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply AssetBrowserView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (ResizeByWheel(event)) {
        return {.handled = true};
    }

    ui::ListView* view = AssetView();
    if (!view || !contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    // 폴더 트리: 누른 행으로 가서 폴더 메뉴를 연다(36장 36.3절 2 — 행 아래 빈 자리는 지금 폴더).
    if (ShowsFavorites() && favoriteTree_->GetGeometry().Contains(event.position)) {
        // Favorites 영역의 빈 자리에는 메뉴가 없다.
        if (event.type == ui::PointerEventType::Up && FolderKeyAt(event.position) != 0) {
            OpenTreeMenu(event.position, event.userId);
        }

        return {.handled = true};
    }

    if (folders_ && folders_->GetGeometry().Contains(event.position)) {
        if (event.type == ui::PointerEventType::Up) {
            OpenTreeMenu(event.position, event.userId);
        }

        return {.handled = true};
    }

    if (!view->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        // 누른 항목이 선택돼 있지 않으면 그것만 고른다(빈 자리는 선택을 비운다 — UE). Ctrl을 누르고
        // 있으면 선택을 두고 어디서나 Add 메뉴를 연다(UE SContentBrowser 5184–5189행).
        const ui::Application* app = ui::Application::Find(*this);
        const bool adds =
            app != nullptr && (app->IsModifierKeyDown(event.userId, input::Key::LeftControl) ||
                               app->IsModifierKeyDown(event.userId, input::Key::RightControl));
        const uint64 key = adds ? 0 : AssetKeyAt(event.position);
        if (!adds && (key == 0 || !view->IsSelected(key))) {
            view->ClearSelection();
            if (key != 0) {
                if (auto selected = view->SetItemSelection(key, true); !selected) {
                    Log::Warning(LogAssetBrowser,
                                 "The Asset Browser could not select the pressed item ({Error})",
                                 ErrorCodeName(selected.Error()));
                }
            }

            UpdateFooter();
        }

        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = OpenContextMenu(inverse.Apply(event.position), key, event.userId);
                !opened) {
                Log::Warning(LogAssetBrowser, "The Asset Browser menu could not open ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

void AssetBrowserView::ArrangePendingForSelfTest() noexcept {
    const ui::Geometry placed = GetGeometry();
    const ui::Geometry geometry =
        placed.size.x > 0 && placed.size.y > 0
            ? placed
            : ui::Geometry::Root(SelfTestArrangeSize, ui::AffineTransform2D{1, 0, 0, 1, 0, 0});
    for (uint32 pass = 0;
         (pendingKey_ != 0 || treePendingKey_ != 0) && pass <= AssetBrowserRevealMaxArranges;
         ++pass) {
        InvalidateLayout();
        if (auto arranged = Arrange(geometry); !arranged) {
            Log::Warning(LogAssetBrowser, "The Asset Browser self-test layout failed ({Error})",
                         ErrorCodeName(arranged.Error()));
        }
    }

    // 정한 크기로 배치했으면 다음 실제 배치가 다시 하게 둔다(행은 그때까지 남는다).
    if (placed.size.x <= 0 || placed.size.y <= 0) {
        InvalidateLayout();
    }
}

bool AssetBrowserView::CheckActions() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    // 하위 폴더 안 첫 에셋이다(그 폴더 카드는 이름 바꾸기만 켜진다). 엔진 콘텐츠는 바꾸지 않는다.
    const AssetBrowserItem* asset = nullptr;
    for (usize at = 0; asset == nullptr && at < model_.ItemCount(); ++at) {
        const AssetBrowserItem& item = model_.ItemAt(at);
        if (IsFolderVisible(item.folder) &&
            model_.Folder(item.folder)->parent != AssetBrowserNoFolder) {
            asset = &item;
        }
    }

    expect(asset != nullptr, "the engine content has an asset below a mount folder");
    if (asset == nullptr) {
        return passed;
    }

    ui::ListView* view = AssetView();
    const AssetBrowserFolder& folder = *model_.Folder(asset->folder);
    // 에셋: 이름 바꾸기·복제·삭제가 켜지고 항목 메뉴·빈 자리 메뉴가 만들어진다.
    Navigate(asset->folder, true);
    expect(view->SetItemSelection(asset->viewKey, true).IsOk(), "an asset can be selected");
    const AssetBrowserMenuState assetState = MenuState();
    expect(assetState.rename && assetState.duplicate && assetState.remove,
           "an asset enables Rename, Duplicate and Delete");
    menuKey_ = asset->viewKey;
    expect(MakeContextMenu().IsOk(), "the asset context menu is built");
    menuKey_ = 0;
    expect(MakeContextMenu().IsOk(), "the empty-space context menu is built");

    // 폴더 카드: 이름 바꾸기만, 마운트 뿌리 카드(All 아래)는 아무것도 켜지지 않는다.
    Navigate(folder.parent, true);
    view = AssetView();
    expect(view->SetItemSelection(folder.viewKey, true).IsOk(), "a folder card can be selected");
    const AssetBrowserMenuState folderState = MenuState();
    expect(folderState.rename && !folderState.duplicate && !folderState.remove,
           "a folder card enables only Rename");
    const AssetBrowserFolder& root = *model_.Folder(folder.parent);
    Navigate(AssetBrowserNoFolder, true);
    view = AssetView();
    expect(view->SetItemSelection(root.viewKey, true).IsOk(), "a mount root card can be selected");
    const AssetBrowserMenuState rootState = MenuState();
    expect(!rootState.rename && !rootState.duplicate && !rootState.remove,
           "a mount root card disables Rename, Duplicate and Delete");
    expect(!BeginAssetDrag(root.viewKey, {}).handled, "a mount root card cannot be dragged");

    // F2는 그 행을 편집 상태로 두고(배치 끝 대기 동작), Escape는 이름과 읽기 전용을 되돌린다.
    Navigate(asset->folder, true);
    view = AssetView();
    expect(view->SetItemSelection(asset->viewKey, true).IsOk(), "the asset can be selected again");

    // 끌기(22.5절 ST8a5c): 고른 에셋을 끌면 그 경로를 싣는다. 지금 폴더와 All은 거부, 조상 폴더는
    // 받는다. 놓지는 않는다(엔진 콘텐츠를 바꾸지 않는다).
    const ui::PointerReply drag = BeginAssetDrag(asset->viewKey, {});
    auto* operation = ui::DragOperationCast<AssetDragOperation>(drag.beginDrag.Get());
    expect(drag.handled && operation != nullptr && operation->Paths().Size() == 1 &&
               operation->Paths()[0] == asset->path.View() &&
               operation->Items()[0].asset == AssetIdOf(asset->viewKey) &&
               operation->Items()[0].type == model_.Type(asset->type).id,
           "dragging an asset carries its path, id and type");
    if (operation != nullptr) {
        const ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = drag.beginDrag};
        expect(DragOverFolder(folder.viewKey, event) == ui::DragOverReply::Reject &&
                   operation->Verdict() == ui::DragOverReply::Reject,
               "the current folder rejects the drop");
        expect(DragOverFolder(AssetBrowserAllViewKey, event) == ui::DragOverReply::Reject,
               "All rejects the drop");
        expect(DragOverFolder(root.viewKey, event) == ui::DragOverReply::Accept &&
                   operation->Verdict() == ui::DragOverReply::Accept,
               "an ancestor folder accepts the drop");
        expect(DragOverFolder(asset->viewKey, event) == ui::DragOverReply::Unhandled,
               "an asset is not a drop target");
        LeaveFolder(event);
        expect(operation->Verdict() == ui::DragOverReply::Unhandled,
               "leaving a folder clears the drag verdict");
    }

    // 바인딩의 지금 Rename chord를 범위 목록에 Process한다(26장 STD88 — 재지정이 먹는 경로).
    expect(commands_ && commands_->Process(ShortcutOf(GenericRenameCommand), false),
           "the Rename chord runs the Asset Browser Rename command");
    expect(ShortcutOf(GenericDeleteCommand).key == input::Key::Delete,
           "the Asset Browser menu shows the Delete binding");
    ArrangePendingForSelfTest();
    AssetBrowserAssetRow* row = AssetRowFor(asset->viewKey);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    expect(editor != nullptr && editor->IsInEditMode() && !editor->IsReadOnly(),
           "F2 puts the selected asset row into name editing");
    if (editor != nullptr) {
        editor->CancelEditMode();
        expect(!editor->IsInEditMode() && editor->IsReadOnly() &&
                   editor->GetText() == asset->Name() &&
                   editor->GetVisibility() == ui::Visibility::Visible,
               "Escape restores the name and the read-only label, and the name stays visible");
    }

    return passed;
}

} // namespace rocks::editor
