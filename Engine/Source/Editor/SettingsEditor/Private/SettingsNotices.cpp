#include "SettingsNotices.h"

#include "SettingsEditorLog.h"
#include "SettingsSession.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 알림 글이다(31장 세부 14 c3 — 재시작 글은 UE SettingsEditorModule과 같다).
constexpr TextLiteral SettingsNoticeWriteFailedText =
    Loc("SettingsEditor.Notice.WriteFailed", "The setting could not be changed");
constexpr TextLiteral SettingsNoticeSaveFailedText =
    Loc("SettingsEditor.Notice.SaveFailed", "The setting was applied but could not be saved");
constexpr TextLiteral SettingsNoticeShadowedText =
    Loc("SettingsEditor.Notice.Shadowed", "{Field} is overridden by {Layer} ({Source})",
        {.note = "Field is a setting name; Layer is a settings layer name such as Session; "
                 "Source is a file path or a command line source."});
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

// 실패·가려짐 알림이 보이는 시간(초)이다(프로젝트 바꾸기 실패 알림과 같다).
constexpr float SettingsNoticeExpire = 6.0f;
// 재시작 알림 폭이다(UE WidthOverride 300 — 글이 바뀌어도 크기가 흔들리지 않게).
constexpr float SettingsNoticeRestartWidth = 300.0f;

} // namespace

SettingsNotices::SettingsNotices(Allocator& allocator, SettingsSession& session,
                                 EditorNotifications* notifications,
                                 ShellExtensions* extensions) noexcept
    : allocator_(allocator), session_(session), notifications_(notifications),
      extensions_(extensions) {
    SettingsNotices* self = this;
    session_.SetOnWritten(SettingsSession::WrittenHandler::CreateLambda(
        [self](const SettingsWriteReport& report) noexcept { self->OnWritten(report); }));
}

SettingsNotices::~SettingsNotices() noexcept {
    session_.SetOnWritten({});
    // 떠 있는 재시작 알림은 단추를 숨기고(Pending을 벗어난다) 사라지게 한다 — 단추 콜백이 이
    // 객체를 부르지 않게.
    if (const SharedPtr<ui::NotificationItem> item = restart_.Lock()) {
        item->SetCompletionState(ui::NotificationCompletionState::None);
        item->ExpireAndFadeout();
    }
}

Result<void> SettingsNotices::RequestRestart() noexcept {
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

void SettingsNotices::OnWritten(const SettingsWriteReport& report) noexcept {
    const auto add = [this](ui::NotificationInfo&& info, bool showLog) noexcept {
        if (notifications_ == nullptr) {
            return;
        }

        if (showLog) {
            (void)notifications_->AddShowLogLink(info);
        }

        // 목록이 없으면 Add가 Warning(글 원문)을 남긴다.
        (void)notifications_->Add(Move(info));
    };

    if (report.error != ErrorCode::None) {
        ++failures_;
        Log::Warning(LogSettingsEditor,
                     "Settings {Branch}.{Section} could not be changed ({Error})", report.branch,
                     report.section, ErrorCodeName(report.error));
        ui::NotificationInfo info(allocator_);
        info.text = Text(SettingsNoticeWriteFailedText);
        info.subText = Text::FromValue(ErrorCodeName(report.error));
        info.defaultState = ui::NotificationCompletionState::Fail;
        info.expireDuration = SettingsNoticeExpire;
        add(Move(info), true);
        return;
    }

    if (report.saveError != ErrorCode::None) {
        ++failures_;
        String path(allocator_);
        if (auto named = session_.Target().FilePath(report.container, report.branch, path);
            !named) {
            path.Clear();
        }

        ui::NotificationInfo info(allocator_);
        info.text = Text(SettingsNoticeSaveFailedText);
        info.subText = Text::FromValue(path.View());
        info.defaultState = ui::NotificationCompletionState::Fail;
        info.expireDuration = SettingsNoticeExpire;
        add(Move(info), true);
    }

    if (report.shadowed != 0 && !report.shadowField.IsEmpty()) {
        ++shadows_;
        ui::NotificationInfo info(allocator_);
        info.text =
            Text::Format(SettingsNoticeShadowedText,
                         {{"Field", Text::FromValue(report.shadowField)},
                          {"Layer", Text::FromValue(config::ConfigLayerName(report.shadowLayer))},
                          {"Source", Text::FromValue(report.shadowSource)}});
        info.expireDuration = SettingsNoticeExpire;
        add(Move(info), false);
    }

    if (report.restartAdded) {
        NotifyRestart();
    }
}

void SettingsNotices::NotifyRestart() noexcept {
    // 떠 있으면 새로 띄우지 않는다(UE OnRestartRequired).
    if (!restart_.IsExpired()) {
        return;
    }

    ++restarts_;
    Log::Info(LogSettingsEditor, "A changed setting takes effect after restarting Rocks Strata");
    if (notifications_ == nullptr) {
        return;
    }

    SettingsNotices* self = this;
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
                if (const SharedPtr<ui::NotificationItem> item = self->restart_.Lock()) {
                    (void)item->SetText(Text(SettingsNoticeRestartingText));
                    item->SetCompletionState(ui::NotificationCompletionState::Success);
                    item->ExpireAndFadeout();
                }

                self->restart_.Reset();
                (void)self->RequestRestart();
            })}) ||
        !info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(SettingsNoticeRestartLaterText),
            .toolTip = Text(SettingsNoticeRestartLaterTipText),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                if (const SharedPtr<ui::NotificationItem> item = self->restart_.Lock()) {
                    (void)item->SetText(Text(SettingsNoticeRestartDismissedText));
                    item->SetCompletionState(ui::NotificationCompletionState::None);
                    item->ExpireAndFadeout();
                }

                self->restart_.Reset();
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
    restart_ = added.Value();
}

} // namespace rocks::editor
