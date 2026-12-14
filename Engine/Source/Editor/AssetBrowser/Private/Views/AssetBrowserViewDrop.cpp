#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActionResult.h"
#include "../Actions/AssetBrowserActions.h"
#include "../Actions/AssetBrowserDropVerdict.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserPathLeaf.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

// Asset Browser 본체의 끌어 놓기 메뉴 부분이다(Docs/Design/RocksStrata 36장 STD189·36.3절 21 —
// UE DragDropHandler::HandleDragDropOnItem): 폴더에 놓으면 그 자리에 Move Here·Copy Here 메뉴를
// 열고, 고른 동작을 항목마다 다시 판정해 한 묶음으로 한 뒤 결과를 알린다(판정 글은
// AssetBrowserDropVerdict).
namespace rocks::editor {

namespace {

// UE DragDropHandler.cpp 문구다.
constexpr TextLiteral MoveCopyHeadingText =
    Loc("AssetBrowser.DropMenu.Heading", "Move/Copy to {Folder}");
constexpr TextLiteral MoveHereText = Loc("AssetBrowser.DropMenu.MoveHere", "Move Here");
constexpr TextLiteral MoveHereToolTipText =
    Loc("AssetBrowser.DropMenu.MoveHereToolTip",
        "Move the dragged items to this folder, preserving the structure of any copied folders.");
constexpr TextLiteral CopyHereText = Loc("AssetBrowser.DropMenu.CopyHere", "Copy Here");
constexpr TextLiteral CopyHereToolTipText =
    Loc("AssetBrowser.DropMenu.CopyHereToolTip",
        "Copy the dragged items to this folder, preserving the structure of any copied folders.");
constexpr TextLiteral DropMovedText =
    Loc("AssetBrowser.DropMenu.Moved",
        "{Count, plural, one {# item} other {# items}} moved to ''.../{Folder}''");
constexpr TextLiteral DropCopiedText =
    Loc("AssetBrowser.DropMenu.Copied",
        "{Count, plural, one {# item} other {# items}} copied to ''.../{Folder}''");
constexpr TextLiteral DropCannotMoveText =
    Loc("AssetBrowser.DropMenu.CannotMove", "Cannot move ''{Name}'' to ''{Folder}''");
constexpr TextLiteral DropCannotCopyText =
    Loc("AssetBrowser.DropMenu.CannotCopy", "Cannot copy ''{Name}'' to ''{Folder}''");

// self-check 끌어 놓기 메뉴 캡처 파일 이름과 여는 자리(본체 좌표)다.
constexpr StringView DropMenuCaptureFileName = "AssetBrowserDropMenu.ppm";
constexpr Vec2 DropMenuCaptureOffset{60.0f, 90.0f};

constexpr TextLiteral DropTargetGoneText =
    Loc("AssetBrowser.DropMenu.TargetGone", "Cannot move or copy to ''{Folder}''");
// self-check가 기대하는 메뉴 글이다(그린 머리는 대문자 — 대소문자 무시 비교).
constexpr StringView DropMenuSelfCheckHeading = "Move/Copy to Engine";
constexpr StringView DropMenuSelfCheckMoveRow = "Move Here";

// self-check가 본 메뉴 항목이다(행이면 글, 머리면 첫 글자 레이블 글).
struct DropMenuSelfCheckItem {
    StringView text;
    bool heading = false;
};

// root 아래 첫 글자 레이블의 글이다(없으면 빈 글).
StringView DropMenuSelfCheckFirstText(ui::Element* root) noexcept {
    if (root == nullptr) {
        return {};
    }

    if (auto* label = ui::ElementCast<ui::TextLabel>(root); label != nullptr) {
        return label->GetText();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (const StringView text = DropMenuSelfCheckFirstText(root->ChildAt(i)); !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

// root 아래 메뉴 행·머리를 그린 차례(깊이 우선)로 모은다. 행 안으로는 들어가지 않는다.
bool CollectDropMenuSelfCheckItems(ui::Element* root, Array<DropMenuSelfCheckItem>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack({.text = row->LabelText()}));
    }

    if (auto* heading = ui::ElementCast<ui::MenuHeading>(root); heading != nullptr) {
        return static_cast<bool>(
            out.TryPushBack({.text = DropMenuSelfCheckFirstText(heading), .heading = true}));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectDropMenuSelfCheckItems(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> AssetBrowserView::OpenDropMenu(Vec2 local, uint32 folder, Span<const StringView> paths,
                                            uint32 user) noexcept {
    const AssetBrowserFolder* target = model_.Folder(folder);
    if (target == nullptr || paths.IsEmpty() || !contextMenu_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    dropPaths_.Clear();
    for (const StringView path : paths) {
        String copy(allocator_);
        if (!copy.TryAssign(path) || !dropPaths_.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto assigned = dropFolder_.TryAssign(target->path.View()); !assigned) {
        return assigned;
    }

    menuFromTree_ = false;
    menuKey_ = 0;
    menuUser_ = user;
    dropMenu_ = true;
    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

void AssetBrowserView::FillDropMenu(ui::MenuBuilder& menu) noexcept {
    const uint32 folder = model_.FindFolderByPath(dropFolder_.View());
    if (folder == AssetBrowserNoFolder) {
        Log::Warning(LogAssetBrowser,
                     "The drop target folder '{Path}' is no longer in the Asset Browser",
                     dropFolder_.View());
        return;
    }

    // 항목마다 따로 본다 — 하나라도 되면 그 행을 둔다(UE bCanMove·bCanCopy).
    bool move = false;
    bool copy = false;
    for (const String& path : dropPaths_) {
        move = move || AssetBrowserActions::CanMoveItem(model_, path.View(), folder);
        copy = copy || AssetBrowserActions::CanCopyItem(model_, path.View(), folder);
    }

    menu.BeginSection(Text::Format(MoveCopyHeadingText, {{"Folder", FolderText(folder)}}));
    AssetBrowserView* self = this;
    if (move) {
        menu.AddEntry(MoveHereText, {.execute = Delegate<void()>::CreateLambda(
                                         [self]() noexcept { self->RunDrop(false); }),
                                     .toolTip = MoveHereToolTipText});
    }

    if (copy) {
        menu.AddEntry(CopyHereText, {.execute = Delegate<void()>::CreateLambda(
                                         [self]() noexcept { self->RunDrop(true); }),
                                     .toolTip = CopyHereToolTipText});
    }
}

void AssetBrowserView::RunDrop(bool copy) noexcept {
    RebuildIfStale();
    dropCopy_ = copy;
    AssetBrowserView* self = this;
    const auto notifyFailure = [self](Text&& text) noexcept {
        if (self->notifications_ == nullptr) {
            return;
        }

        ui::NotificationInfo info(self->allocator_);
        info.text = Move(text);
        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)self->notifications_->Add(Move(info));
    };

    // 대상이 그 사이 사라졌으면 한 번만 알린다(항목마다 되풀이하지 않는다).
    const uint32 folder = model_.FindFolderByPath(dropFolder_.View());
    if (folder == AssetBrowserNoFolder) {
        Log::Warning(LogAssetBrowser,
                     "The drop target folder '{Path}' is no longer in the Asset "
                     "Browser; nothing was moved or copied",
                     dropFolder_.View());
        notifyFailure(Text::Format(DropTargetGoneText, {{"Folder", DropFolderText()}}));
        return;
    }

    Array<StringView> sources(allocator_);
    Array<StringView> paths(allocator_);
    Array<StringView> skipped(allocator_);
    bool listed = static_cast<bool>(sources.TryReserve(dropPaths_.Size()));
    for (usize at = 0; listed && at < dropPaths_.Size(); ++at) {
        listed = static_cast<bool>(sources.TryPushBack(dropPaths_[at].View()));
    }

    if (!listed ||
        !AssetBrowserDropVerdict::Filter(model_, sources.View(), folder, copy, paths, skipped)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start the drop (out of memory)");
        return;
    }

    // 안 되는 항목은 건너뛰고 알린다(UE ShowErrorNotifcation — 섞어 끈 항목 가운데 고른 동작이 안
    // 되는 것, 또는 메뉴를 연 뒤 바뀐 것).
    for (const StringView path : skipped) {
        Log::Warning(LogAssetBrowser, "The Asset Browser cannot {Action} '{Path}' to '{Folder}'",
                     copy ? StringView("copy") : StringView("move"), path, dropFolder_.View());
        notifyFailure(Text::Format(
            copy ? DropCannotCopyText : DropCannotMoveText,
            {{"Name", Text::FromValue(AssetBrowserPathLeaf(path))}, {"Folder", DropFolderText()}}));
    }

    if (paths.IsEmpty() || !actions_) {
        NotifyDrop(0);
        return;
    }

    actionUser_ = menuUser_;
    auto done = AssetBrowserActions::DoneCallback::CreateRaw(this, &AssetBrowserView::OnDropDone);
    const Result<void> started =
        copy ? actions_->CopyTo(paths.View(), dropFolder_.View(), Move(done))
             : actions_->MoveTo(paths.View(), dropFolder_.View(), Move(done));
    if (!started) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start to {Action} ({Error})",
                     copy ? StringView("copy") : StringView("move"),
                     ErrorCodeName(started.Error()));
    }
}

void AssetBrowserView::OnDropDone(const AssetBrowserActionResult& result) noexcept {
    // 결과 항목 수(옮긴 에셋·폴더, 사본·복사한 폴더 뿌리)를 알린 뒤 다른 동작과 같이 고른다.
    NotifyDrop(result.select.Size());
    OnActionDone(result);
}

void AssetBrowserView::NotifyDrop(usize count) noexcept {
    if (notifications_ == nullptr) {
        Log::Info(LogAssetBrowser, "{Count} Asset Browser items were {Action} to '{Folder}'", count,
                  dropCopy_ ? StringView("copied") : StringView("moved"), dropFolder_.View());
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(dropCopy_ ? DropCopiedText : DropMovedText,
                             {{"Count", static_cast<int64>(count)}, {"Folder", DropFolderText()}});
    info.defaultState = count > 0 ? ui::NotificationCompletionState::Success
                                  : ui::NotificationCompletionState::None;
    (void)notifications_->Add(Move(info));
}

Text AssetBrowserView::DropFolderText() const noexcept {
    const uint32 folder = model_.FindFolderByPath(dropFolder_.View());
    return folder != AssetBrowserNoFolder
               ? FolderText(folder)
               : Text::FromValue(AssetBrowserPathLeaf(dropFolder_.View()));
}

bool AssetBrowserView::CheckDropMenu(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    // 엔진 마운트 하위 폴더 안 첫 에셋이다(CheckActions와 같은 고르기).
    const AssetBrowserItem* asset = nullptr;
    for (usize at = 0; asset == nullptr && at < model_.ItemCount(); ++at) {
        const AssetBrowserItem& item = model_.ItemAt(at);
        const AssetBrowserFolder* folder = model_.Folder(item.folder);
        if (IsFolderVisible(item.folder) && folder->parent != AssetBrowserNoFolder &&
            item.path.View().StartsWith(EngineMount)) {
            asset = &item;
        }
    }

    const uint32 engine = model_.FindFolderByPath(EngineMount);
    const uint32 game = model_.FindFolderByPath(GameMount);
    if (!expect(asset != nullptr && engine != AssetBrowserNoFolder &&
                    game != AssetBrowserNoFolder && contextMenu_,
                "the engine content has an asset below a mount folder for the drop menu")) {
        return passed;
    }

    // 같은 마운트 조상에는 옮기기만, `/Game`에는 복사만 된다(36.3절 21).
    const StringView paths[] = {asset->path.View()};
    const AssetBrowserDropVerdict onEngine = AssetBrowserDropVerdict::Judge(model_, paths, engine);
    expect(onEngine.accepted && onEngine.move && !onEngine.copy,
           "an engine asset dropped on the /Engine root can only be moved");
    const AssetBrowserDropVerdict onGame = AssetBrowserDropVerdict::Judge(model_, paths, game);
    expect(onGame.accepted && !onGame.move && onGame.copy,
           "an engine asset dropped on /Game can only be copied");

    // 메뉴가 만들어지고 열린다(실행하지 않는다). 캡처는 Move Here 한 행이다.
    Navigate(engine, true);
    if (expect(OpenDropMenu(DropMenuCaptureOffset, engine, paths, 0).IsOk(),
               "the drop menu opens on the /Engine root")) {
        expect(dropMenu_ && dropFolder_.View() == EngineMount && dropPaths_.Size() == 1,
               "the drop menu keeps the dragged path and the target folder");
        // 그린 항목: 머리 "Move/Copy to Engine"과 Move Here 한 행(Copy Here 없음).
        Array<DropMenuSelfCheckItem> items(allocator_);
        const bool collected = CollectDropMenuSelfCheckItems(contextMenu_->MenuContent(), items);
        usize rows = 0;
        bool heading = false;
        bool moveRow = false;
        for (const DropMenuSelfCheckItem& item : items) {
            rows += item.heading ? 0 : 1;
            heading = heading || (item.heading &&
                                  EqualsIgnoringAsciiCase(item.text, DropMenuSelfCheckHeading));
            moveRow = moveRow || (!item.heading && item.text == DropMenuSelfCheckMoveRow);
        }

        if (!expect(collected && heading && moveRow && rows == 1,
                    "the drop menu shows the Move/Copy heading and only Move Here")) {
            for (const DropMenuSelfCheckItem& item : items) {
                Log::Info(LogAssetBrowser, "Drop menu item: '{Text}' (heading {Heading})",
                          item.text, item.heading);
            }
        }

        if (context.capture.IsBound()) {
            expect(context.capture.Execute(DropMenuCaptureFileName),
                   "the Asset Browser drop menu is captured");
        }

        contextMenu_->Close();
    }

    dropMenu_ = false;
    dropPaths_.Clear();
    dropFolder_.Clear();
    return passed;
}

} // namespace rocks::editor
