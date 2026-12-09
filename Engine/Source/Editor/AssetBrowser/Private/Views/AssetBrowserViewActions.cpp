#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetBrowserDragOperation.h"
#include "AssetBrowserImportDialog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Asset Browser 본체의 조작 부분이다(Docs/Design/RocksStrata 22.5절 ST8a5b 2·3·4·5·7·8): 단축키,
// 문맥 메뉴, 이름 편집, 동작 뒤 갱신·고르기, 배치 끝 대기 동작, self-test 조작 검사.
namespace rocks::editor {

namespace {

constexpr TextLiteral RenameMenuText = Loc("AssetBrowser.Menu.Rename", "Rename");
constexpr TextLiteral DuplicateMenuText = Loc("AssetBrowser.Menu.Duplicate", "Duplicate");
constexpr TextLiteral DeleteMenuText = Loc("AssetBrowser.Menu.Delete", "Delete");
constexpr TextLiteral ShowInFolderMenuText =
    Loc("AssetBrowser.Menu.ShowInFolder", "Show in Folder");
constexpr TextLiteral CopyPathMenuText = Loc("AssetBrowser.Menu.CopyPath", "Copy Path");
constexpr TextLiteral ImportToMenuText =
    Loc("AssetBrowser.Menu.ImportTo", "Import to ''{Folder}''...");
constexpr TextLiteral ReimportMenuText = Loc("AssetBrowser.Menu.Reimport", "Reimport");
constexpr TextLiteral NewLevelMenuText = Loc("AssetBrowser.Menu.NewLevel", "New Level");
constexpr TextLiteral ReimportWithNewFileMenuText =
    Loc("AssetBrowser.Menu.ReimportWithNewFile", "Reimport with New File...");
// 배치되지 않은 본체를 self-test가 배치할 크기다(행이 생기게).
constexpr Vec2 SelfTestArrangeSize{960, 640};

// 동작을 시작하지 못한 이유를 경고한다(진행 중 Busy 포함 — 조용히 버리지 않는다).
void WarnStart(const Result<void>& started, StringView action) noexcept {
    if (!started) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start to {Action} ({Error})",
                     action, ErrorCodeName(started.Error()));
    }
}

Delegate<bool()> Enabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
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
    auto dialog = SharedPtr<AssetBrowserImportDialog>::TryMake(
        allocator_, allocator_, session_.Importers(), types_, texts_);
    if (!actions || !dialog) {
        return Result<void>::Failure(!actions ? actions.Error() : dialog.Error());
    }

    dialog.Value()->SetOnPicked(AssetBrowserImportDialog::PickedCallback::CreateRaw(
        this, &AssetBrowserView::OnFilesPicked));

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
        if (!entry.IsValid()) {
            return {};
        }

        assets = assets && !entry.folder;
    }

    // 폴더 삭제·복제는 ST8a에 없다(STD48). 마운트 뿌리 카드는 이름을 바꾸지 않는다.
    AssetBrowserMenuState state{.rename = false, .duplicate = assets, .remove = assets};
    // 재임포트는 고른 에셋이 모두 소유 기록일 때다(23.5절 세부 4 — 색인 요약).
    state.reimport = assets && session_.CanImport();
    for (usize at = 0; state.reimport && at < keys.Size(); ++at) {
        state.reimport = IsImportOwned(PathOfKey(keys[at]));
    }

    state.reimportWithFile = state.reimport && keys.Size() == 1;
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
    if (model_.Revision() != session_.Revision()) {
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
    WarnStart(actions_->Rename(PathOfKey(key), name,
                               AssetBrowserActions::DoneCallback::CreateRaw(
                                   this, &AssetBrowserView::OnActionDone)),
              "rename");
}

void AssetBrowserView::OnActionDone(const AssetBrowserActionResult& result) noexcept {
    // 알림을 기다리지 않고 바로 다시 만든다(같은 revision 알림은 건너뛴다 — 22.5절 ST8a5b 7).
    if (result.changed) {
        Rebuild();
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

void AssetBrowserView::ShowInFolder(uint64 key) noexcept {
    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        return;
    }

    // 검색을 비우고 그 폴더로 간다(UE SyncToItems — 숨기는 형식 필터도 끈다).
    const uint32 folder =
        entry.folder ? model_.Folder(entry.index)->parent : model_.ItemAt(entry.index).folder;
    query_.Clear();
    if (auto cleared = search_->SetText(StringView()); !cleared) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not clear the search ({Error})",
                     ErrorCodeName(cleared.Error()));
    }

    Navigate(folder, true);
    ui::ListView* view = AssetView();
    if (!view->FindIndex(key) && !typeFilter_.IsEmpty()) {
        typeFilter_.Clear();
        RefreshAssets(false);
    }

    if (auto selected = view->SetItemSelection(key, true); !selected) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not select item {Key} ({Error})",
                     key, ErrorCodeName(selected.Error()));
        return;
    }

    UpdateFooter();
    RequestReveal(key, false, 0);
}

void AssetBrowserView::CopyPath(uint64 key) noexcept {
    const StringView path = PathOfKey(key);
    if (path.IsEmpty()) {
        return;
    }

    if (auto written = platform::WriteClipboardText(path); !written) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not copy '{Path}' ({Error})", path,
                     ErrorCodeName(written.Error()));
    }
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeContextMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    AssetBrowserView* self = this;
    const uint32 user = menuUser_;
    const uint64 key = menuKey_;
    const bool idle = actions_ && !actions_->IsBusy();
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.BeginSection();
    if (key == 0) {
        // 빈 자리: 되돌리기 두 항목이다(대상 기록 이름 — 22.5절 ST8a5b 5).
        const AssetOperationHistory& history = session_.History();
        menu.AddEntry(
            AssetBrowserActions::HistoryLabel(allocator_, history.PeekUndo(), true),
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->UndoChange(); }),
             .canExecute = Enabled(idle && history.CanUndo())},
            ui::KeyChord{.key = input::Key::Z, .control = true});
        menu.AddEntry(
            AssetBrowserActions::HistoryLabel(allocator_, history.PeekRedo(), false),
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RedoChange(); }),
             .canExecute = Enabled(idle && history.CanRedo())},
            ui::KeyChord{.key = input::Key::Y, .control = true});
        menu.AddSeparator();
        menu.AddEntry(
            Text::Format(ImportToMenuText, {{"Folder", Text::FromValue(ImportFolderPath())}}),
            {.execute =
                 Delegate<void()>::CreateLambda([self]() noexcept { self->OpenImportDialog(); }),
             .canExecute = Enabled(CanImportHere())});
        menu.AddEntry(NewLevelMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->CreateLevelAt(0, user); }),
                       .canExecute = Enabled(CanCreateLevelAt(0))});
    } else {
        const AssetBrowserMenuState state = MenuState();
        // 폴더 카드면 그 폴더 안에 새 레벨을 만든다(24장 STD68).
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (entry.IsValid() && entry.folder) {
            menu.AddEntry(NewLevelMenuText,
                          {.execute = Delegate<void()>::CreateLambda(
                               [self, key, user]() noexcept { self->CreateLevelAt(key, user); }),
                           .canExecute = Enabled(CanCreateLevelAt(key))});
            menu.AddSeparator();
        }

        menu.AddEntry(RenameMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->BeginRename(user); }),
                       .canExecute = Enabled(state.rename)},
                      ui::KeyChord{.key = input::Key::F2});
        menu.AddEntry(DuplicateMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->DuplicateSelection(user); }),
                       .canExecute = Enabled(state.duplicate)},
                      ui::KeyChord{.key = input::Key::D, .control = true});
        menu.AddEntry(DeleteMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DeleteSelection(); }),
                       .canExecute = Enabled(state.remove)},
                      ui::KeyChord{.key = input::Key::Delete});
        menu.AddSeparator();
        menu.AddEntry(ReimportMenuText, {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->ReimportSelection(); }),
                                         .canExecute = Enabled(state.reimport)});
        menu.AddEntry(ReimportWithNewFileMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->ReimportSelectionWithNewFile(); }),
                       .canExecute = Enabled(state.reimportWithFile && idle)});
        menu.AddSeparator();
        menu.AddEntry(ShowInFolderMenuText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, key]() noexcept { self->ShowInFolder(key); })});
        menu.AddEntry(CopyPathMenuText, {.execute = Delegate<void()>::CreateLambda(
                                             [self, key]() noexcept { self->CopyPath(key); })});
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Result<void> AssetBrowserView::OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept {
    menuKey_ = key;
    menuUser_ = user;
    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

ui::KeyReply AssetBrowserView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    // 명령 키는 Ctrl·Cmd 둘 다 받는다(UiToolkit 22.7a절). 편집 중인 글자 상자가 먼저 받는다.
    const bool command = key.chord.control || key.chord.super;
    switch (key.input.key) {
    case input::Key::F2:
        BeginRename(key.user);
        return ui::KeyReply::Handled();
    case input::Key::Delete:
        DeleteSelection();
        return ui::KeyReply::Handled();
    case input::Key::D:
        if (command) {
            DuplicateSelection(key.user);
            return ui::KeyReply::Handled();
        }

        break;
    case input::Key::Z:
        if (command) {
            key.chord.shift ? RedoChange() : UndoChange();
            return ui::KeyReply::Handled();
        }

        break;
    case input::Key::Y:
        if (command) {
            RedoChange();
            return ui::KeyReply::Handled();
        }

        break;
    default:
        break;
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply AssetBrowserView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::ListView* view = AssetView();
    if (!view || !contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up) ||
        !view->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        // 누른 항목이 선택돼 있지 않으면 그것만 고른다(빈 자리는 선택을 비운다 — UE).
        const uint64 key = AssetKeyAt(event.position);
        if (key == 0 || !view->IsSelected(key)) {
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
    auto* operation = ui::DragOperationCast<AssetBrowserDragOperation>(drag.beginDrag.Get());
    expect(drag.handled && operation != nullptr && operation->Paths().Size() == 1 &&
               operation->Paths()[0] == asset->path.View(),
           "dragging an asset carries its path");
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

    BeginRename(0);
    const ui::Geometry placed = GetGeometry();
    const ui::Geometry geometry =
        placed.size.x > 0 && placed.size.y > 0
            ? placed
            : ui::Geometry::Root(SelfTestArrangeSize, ui::AffineTransform2D{1, 0, 0, 1, 0, 0});
    for (uint32 pass = 0; pendingKey_ != 0 && pass <= AssetBrowserRevealMaxArranges; ++pass) {
        InvalidateLayout();
        if (auto arranged = Arrange(geometry); !arranged) {
            Log::Warning(LogAssetBrowser, "The Asset Browser self-test layout failed ({Error})",
                         ErrorCodeName(arranged.Error()));
        }
    }

    AssetBrowserAssetRow* row = AssetRowFor(asset->viewKey);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    expect(editor != nullptr && editor->IsInEditMode() && !editor->IsReadOnly(),
           "F2 puts the selected asset row into name editing");
    if (editor != nullptr) {
        editor->CancelEditMode();
        expect(!editor->IsInEditMode() && editor->IsReadOnly() &&
                   editor->GetText() == asset->Name(),
               "Escape restores the name and the read-only label");
    }

    if (placed.size.x <= 0 || placed.size.y <= 0) {
        InvalidateLayout();
    }

    return passed;
}

} // namespace rocks::editor
