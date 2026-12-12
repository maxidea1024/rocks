#include "SettingsRestartNotice.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 재시작 알림 글이다(31장 세부 14 c3 — UE SettingsEditorModule과 같다).
constexpr TextLiteral SettingsNoticeRestartText =
    Loc("SettingsEditor.Notice.RestartRequired", "Restart required to apply new settings");
constexpr TextLiteral SettingsNoticeRestartNowText =
    Loc("SettingsEditor.Notice.RestartNow", "Restart Now");
constexpr TextLiteral SettingsNoticeRestartNowTipText =
    Loc("SettingsEditor.Notice.RestartNowTip", "Restart now to finish applying your new settings.");
constexpr TextLiteral SettingsNoticeRestartLaterText =
    Loc("SettingsEditor.Notice.RestartLater", "Restart Later");
constexpr TextLiteral SettingsNoticeRestartLaterTipText =
    Loc("SettingsEditor.Notice.RestartLaterTip",
        "Dismiss this notification without restarting. Some new settings will not be applied.");
constexpr TextLiteral SettingsNoticeRestartingText =
    Loc("SettingsEditor.Notice.Restarting", "Restarting...");
constexpr TextLiteral SettingsNoticeRestartDismissedText =
    Loc("SettingsEditor.Notice.RestartDismissed", "Restart Dismissed...");

// 재시작 알림 폭이다(UE WidthOverride 300 — 글이 바뀌어도 크기가 흔들리지 않게).
constexpr float SettingsNoticeRestartWidth = 300.0f;

} // namespace

SettingsRestartNotice::SettingsRestartNotice(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

SettingsRestartNotice::~SettingsRestartNotice() noexcept {
    // 떠 있는 알림은 단추를 숨기고(Pending을 벗어난다) 사라지게 한다 — 단추 콜백이 이 객체를
    // 부르지 않게.
    if (const SharedPtr<ui::NotificationItem> item = item_.Lock()) {
        item->SetCompletionState(ui::NotificationCompletionState::None);
        item->ExpireAndFadeout();
    }
}

Result<void> SettingsRestartNotice::RequestRestart() noexcept {
    if (extensions_ == nullptr) {
        Log::Warning(LogSettingsEditor, "Rocks Strata cannot restart: no shell is attached");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto requested = extensions_->RequestRestart();
    if (!requested) {
        Log::Warning(LogSettingsEditor, "The restart could not be requested ({Error})",
                     ErrorCodeName(requested.Error()));
    }

    return requested;
}

void SettingsRestartNotice::Notify() noexcept {
    // 떠 있으면 새로 띄우지 않는다(UE OnRestartRequired).
    if (!item_.IsExpired()) {
        return;
    }

    ++count_;
    Log::Info(LogSettingsEditor, "A changed setting takes effect after restarting Rocks Strata");
    if (notifications_ == nullptr) {
        return;
    }

    SettingsRestartNotice* self = this;
    ui::NotificationInfo info(allocator_);
    info.text = Text(SettingsNoticeRestartText);
    info.fireAndForget = false;
    info.useThrobber = false;
    info.useSuccessFailIcons = false;
    info.widthOverride = SettingsNoticeRestartWidth;
    if (!info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(SettingsNoticeRestartNowText),
            .toolTip = Text(SettingsNoticeRestartNowTipText),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                if (const SharedPtr<ui::NotificationItem> item = self->item_.Lock()) {
                    (void)item->SetText(Text(SettingsNoticeRestartingText));
                    item->SetCompletionState(ui::NotificationCompletionState::Success);
                    item->ExpireAndFadeout();
                }

                self->item_.Reset();
                (void)self->RequestRestart();
            })}) ||
        !info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(SettingsNoticeRestartLaterText),
            .toolTip = Text(SettingsNoticeRestartLaterTipText),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                if (const SharedPtr<ui::NotificationItem> item = self->item_.Lock()) {
                    (void)item->SetText(Text(SettingsNoticeRestartDismissedText));
                    item->SetCompletionState(ui::NotificationCompletionState::None);
                    item->ExpireAndFadeout();
                }

                self->item_.Reset();
            })})) {
        Log::Warning(LogSettingsEditor, "The restart notification could not be built ({Error})",
                     ErrorCodeName(ErrorCode::OutOfMemory));
        return;
    }

    auto added = notifications_->Add(Move(info));
    if (!added) {
        return;
    }

    added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
    item_ = added.Value();
}

} // namespace rocks::editor
