#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActionResult.h"
#include "../Actions/AssetBrowserActions.h"
#include "../Actions/AssetBrowserDropVerdict.h"
#include "../AssetBrowserLog.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Popups/MenuAnchor.h>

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

// 논리 경로의 마지막 구성 요소다.
StringView DropPathLeaf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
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
    const uint32 folder = model_.FindFolderByPath(dropFolder_.View());
    Array<StringView> paths(allocator_);
    for (const String& path : dropPaths_) {
        const bool allowed = folder != AssetBrowserNoFolder &&
                             (copy ? AssetBrowserActions::CanCopyItem(model_, path.View(), folder)
                                   : AssetBrowserActions::CanMoveItem(model_, path.View(), folder));
        if (allowed) {
            if (!paths.TryPushBack(path.View())) {
                Log::Warning(LogAssetBrowser,
                             "The Asset Browser could not start the drop (out of memory)");
                return;
            }

            continue;
        }

        // 안 되는 항목은 건너뛰고 알린다(UE ShowErrorNotifcation — 메뉴를 연 뒤 바뀐 것).
        Log::Warning(LogAssetBrowser, "The Asset Browser cannot {Action} '{Path}' to '{Folder}'",
                     copy ? StringView("copy") : StringView("move"), path.View(),
                     dropFolder_.View());
        if (notifications_ != nullptr) {
            ui::NotificationInfo info(allocator_);
            info.text = Text::Format(copy ? DropCannotCopyText : DropCannotMoveText,
                                     {{"Name", Text::FromValue(DropPathLeaf(path.View()))},
                                      {"Folder", DropFolderText()}});
            info.defaultState = ui::NotificationCompletionState::Fail;
            (void)notifications_->Add(Move(info));
        }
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
    return folder != AssetBrowserNoFolder ? FolderText(folder)
                                          : Text::FromValue(DropPathLeaf(dropFolder_.View()));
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
