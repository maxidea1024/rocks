#include "FoliageSpawnNotifier.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Panel/FoliageAssetEntry.h"
#include "FoliageSpawnReport.h"
#include "FoliageSpawnText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <Foliage/FoliageAllocator.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks {

namespace {

constexpr TextLiteral SpawnContinueText = Loc("Foliage.Spawn.Continue", "Continue");
constexpr TextLiteral SpawnContinueToolTip =
    Loc("Foliage.Spawn.ContinueToolTip", "Plant the foliage without a way to undo it");
constexpr TextLiteral SpawnCancelToolTip =
    Loc("Foliage.Spawn.CancelToolTip", "Stop and leave the level as it is");

void WarnSpawnNotice(const Result<void>& done) noexcept {
    if (!done) {
        Log::Warning(LogFoliageEditor, "The foliage notification could not be updated: {Error}",
                     ErrorCodeName(done.Error()));
    }
}

ui::NotificationCompletionState SpawnEndState(const FoliageSpawnReport& report) noexcept {
    if (report.error == ErrorCode::Cancelled) {
        return ui::NotificationCompletionState::None;
    }

    return report.error != ErrorCode::None || report.HasNothing()
               ? ui::NotificationCompletionState::Fail
               : ui::NotificationCompletionState::Success;
}

// 까닭이 출력 로그에 있는지다.
bool IsSpawnLogged(const FoliageSpawnReport& report) noexcept {
    return report.error != ErrorCode::None && report.error != ErrorCode::Cancelled &&
           report.error != ErrorCode::CapacityExceeded;
}

} // namespace

FoliageSpawnNotifier::FoliageSpawnNotifier(Parts&& parts) noexcept : parts_(Move(parts)) {
}

FoliageSpawnNotifier::~FoliageSpawnNotifier() {
    // Pending을 벗어나면 단추가 숨는다. 이 객체가 없어진 뒤에 눌리지 않는다.
    if (const SharedPtr<ui::NotificationItem> item = item_.Lock()) {
        item->SetCompletionState(ui::NotificationCompletionState::None);
        item->ExpireAndFadeout();
    }
}

editor::EditorNotifications* FoliageSpawnNotifier::Notifications() const noexcept {
    const editor::PanelServices* const shell = parts_.shell.Execute();
    return shell != nullptr ? shell->notifications : nullptr;
}

SharedPtr<ui::NotificationItem> FoliageSpawnNotifier::Running() noexcept {
    if (SharedPtr<ui::NotificationItem> item = item_.Lock()) {
        return item;
    }

    editor::EditorNotifications* const notifications = Notifications();
    if (notifications == nullptr) {
        return {};
    }

    FoliageSpawnNotifier* const self = this;
    ui::NotificationInfo info(FoliageAllocator());
    info.text = FoliageSpawnTitleText();
    info.fireAndForget = false;
    info.expireDuration = ResultSeconds;
    info.defaultState = ui::NotificationCompletionState::Pending;
    ui::NotificationButtonInfo proceed;
    proceed.text = Text(SpawnContinueText);
    proceed.toolTip = Text(SpawnContinueToolTip);
    proceed.onClicked = Delegate<void()>::CreateLambda(
        [self]() noexcept { (void)self->parts_.continued.ExecuteIfBound(); });
    proceed.isVisible = Delegate<bool(ui::NotificationCompletionState)>::CreateLambda(
        [self](ui::NotificationCompletionState state) noexcept {
            return state == ui::NotificationCompletionState::Pending && self->isAsking_;
        });
    ui::NotificationButtonInfo cancel;
    cancel.text = Text(ui::CommonText::Cancel);
    cancel.toolTip = Text(SpawnCancelToolTip);
    cancel.onClicked = Delegate<void()>::CreateLambda(
        [self]() noexcept { (void)self->parts_.cancelled.ExecuteIfBound(); });
    if (!info.buttons.TryPushBack(Move(proceed)) || !info.buttons.TryPushBack(Move(cancel))) {
        WarnSpawnNotice(Result<void>::Failure(ErrorCode::OutOfMemory));
        return {};
    }

    // 띄우지 못한 까닭은 Add가 남긴다.
    auto added = notifications->Add(Move(info));
    if (!added) {
        return {};
    }

    item_ = added.Value();
    shown_ = {};
    shown_.stage = FoliageSpawnStage::Stopped;
    return Move(added.Value());
}

void FoliageSpawnNotifier::SetAsking(ui::NotificationItem& item, bool isAsking) noexcept {
    if (isAsking_ != isAsking) {
        isAsking_ = isAsking;
        item.RefreshButtons();
    }
}

void FoliageSpawnNotifier::OnSpawnProgress(const FoliageSpawnProgress& progress) noexcept {
    const SharedPtr<ui::NotificationItem> item = Running();
    if (item == nullptr) {
        return;
    }

    SetAsking(*item, false);
    if (shown_.stage == progress.stage && shown_.done == progress.done &&
        shown_.total == progress.total) {
        return;
    }

    shown_ = progress;
    WarnSpawnNotice(item->SetSubText(FoliageSpawnStageText(progress)));
}

void FoliageSpawnNotifier::OnSpawnQuestion(usize count) noexcept {
    const SharedPtr<ui::NotificationItem> item = Running();
    if (item == nullptr) {
        return;
    }

    // 물은 뒤에 진행이 다시 오면 글을 새로 적는다.
    shown_ = {};
    shown_.stage = FoliageSpawnStage::Stopped;
    WarnSpawnNotice(item->SetSubText(FoliageSpawnQuestionText(count)));
    SetAsking(*item, true);
}

void FoliageSpawnNotifier::OnSpawnEnded(const FoliageSpawnReport& report) noexcept {
    const SharedPtr<ui::NotificationItem> item = Running();
    item_.Reset();
    isAsking_ = false;
    if (item == nullptr) {
        return;
    }

    // 알림은 셸이 사라진 뒤에도 잠시 남는다.
    const editor::PanelServices* const shell = parts_.shell.Execute();
    const StringView asset =
        shell != nullptr ? FindFoliageAssetName(shell->assets, report.problem) : StringView();
    WarnSpawnNotice(item->SetText(FoliageSpawnEndText(report, asset)));
    WarnSpawnNotice(item->SetSubText(FoliageSpawnEndDetail(report)));
    if (IsSpawnLogged(report) && shell != nullptr && shell->notifications != nullptr) {
        ui::NotificationInfo link(FoliageAllocator());
        if (shell->notifications->AddShowLogLink(link)) {
            WarnSpawnNotice(item->SetHyperlink(Move(link.onHyperlink), link.hyperlinkText));
        }
    }

    item->SetCompletionState(SpawnEndState(report));
    item->ExpireAndFadeout();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
