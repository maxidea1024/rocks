#include "SettingsNotices.h"

#include "SettingsEditorLog.h"
#include "SettingsRestartNotice.h"
#include "SettingsSession.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 알림 글이다(31장 세부 14 c3 — 재시작 알림은 SettingsRestartNotice).
constexpr TextLiteral SettingsNoticeWriteFailedText =
    Loc("SettingsEditor.Notice.WriteFailed", "The setting could not be changed");
constexpr TextLiteral SettingsNoticeSaveFailedText =
    Loc("SettingsEditor.Notice.SaveFailed", "The setting was applied but could not be saved");
constexpr TextLiteral SettingsNoticeShadowedText =
    Loc("SettingsEditor.Notice.Shadowed", "{Field} is overridden by {Layer} ({Source})",
        {.note = "Field is a setting name; Layer is a settings layer name such as Session; "
                 "Source is a file path or a command line source."});
// 실패·가려짐 알림이 보이는 시간(초)이다(프로젝트 바꾸기 실패 알림과 같다).
constexpr float SettingsNoticeExpire = 6.0f;
} // namespace

SettingsNotices::SettingsNotices(Allocator& allocator, SettingsSession& session,
                                 EditorNotifications* notifications,
                                 SettingsRestartNotice& restart) noexcept
    : allocator_(allocator), session_(session), notifications_(notifications), restart_(restart) {
    SettingsNotices* self = this;
    session_.SetOnWritten(SettingsSession::WrittenHandler::CreateLambda(
        [self](const SettingsWriteReport& report) noexcept { self->OnWritten(report); }));
}

SettingsNotices::~SettingsNotices() noexcept {
    session_.SetOnWritten({});
}

Result<void> SettingsNotices::RequestRestart() noexcept {
    return restart_.RequestRestart();
}

uint32 SettingsNotices::RestartNotices() const noexcept {
    return restart_.Count();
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
        restart_.Notify();
    }
}

} // namespace rocks::editor
