#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class NotificationItem;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class SettingsSession;
class ShellExtensions;
struct SettingsWriteReport;

// 설정 쓰기 알림이다(Docs/Design/RocksStrata 31장 세부 14 c3·STD136 — UE SettingsEditorModule의
// FApplicationRestartRequiredNotification과 쓰기 실패 알림). 세션 쓰기 결과(SettingsSession::
// SetOnWritten)마다 다음을 띄운다:
//   - 쓰기 실패: Fail "The setting could not be changed" + 오류 이름 + Show Log.
//   - 저장 실패: Fail "The setting was applied but could not be saved" + 파일 경로 + Show Log.
//   - 가려진 쓰기: "{Field} is overridden by {Layer} ({Source})".
//   - 재시작 대기가 늘면: "Restart required to apply new settings" + Restart Now·Restart Later(UE와
//     같이 하나만 — 떠 있으면 새로 띄우지 않는다). Restart Now는 셸 재시작 요청이다.
// 패널 둘이 같은 세션을 쓰므로 알림은 세션 수명인 이 객체 하나가 띄운다(패널마다 띄우지 않는다).
//
// 수명: 세션 host가 세션과 함께 만들고 세션보다 먼저 부순다. notifications·extensions는 셸 모듈
// 수명이고 없을 수 있다(시험 — 그때는 로그만 남긴다). 소유 스레드 전용이다.
class SettingsNotices {
public:
    SettingsNotices(Allocator& allocator, SettingsSession& session,
                    EditorNotifications* notifications, ShellExtensions* extensions) noexcept;
    ~SettingsNotices() noexcept;

    SettingsNotices(const SettingsNotices&) = delete;
    SettingsNotices& operator=(const SettingsNotices&) = delete;

    // 셸 재시작을 요청한다(Restart Now — 절 머리 링크도 부른다). 오류: 셸 확장이 없음 NotReady,
    // ShellExtensions::RequestRestart의 오류(Warning을 남긴다).
    Result<void> RequestRestart() noexcept;

    // 띄운 알림 수다(시험 — 알림 서비스가 없어 로그만 남긴 것도 센다).
    uint32 FailureNotices() const noexcept {
        return failures_;
    }

    uint32 ShadowNotices() const noexcept {
        return shadows_;
    }

    uint32 RestartNotices() const noexcept {
        return restarts_;
    }

private:
    void OnWritten(const SettingsWriteReport& report) noexcept;
    void NotifyRestart() noexcept;

    Allocator& allocator_;
    SettingsSession& session_;
    EditorNotifications* notifications_ = nullptr;
    ShellExtensions* extensions_ = nullptr;
    // 떠 있는 재시작 알림이다(UE NotificationPtr — 사라지면 다시 띄울 수 있다).
    WeakPtr<ui::NotificationItem> restart_;
    uint32 failures_ = 0;
    uint32 shadows_ = 0;
    uint32 restarts_ = 0;
};

} // namespace rocks::editor
