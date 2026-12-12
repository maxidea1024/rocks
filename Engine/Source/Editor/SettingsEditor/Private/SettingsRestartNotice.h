#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {
class NotificationItem;
} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// 재시작 알림이다(Docs/Design/RocksStrata 31장 세부 14 c3·STD136 — UE SettingsEditorModule의
// FApplicationRestartRequiredNotification): "Restart required to apply new settings" + Restart
// Now·Restart Later. 떠 있으면 새로 띄우지 않는다(UE와 같이 하나만). Restart Now는 셸 재시작
// 요청이다.
//
// 수명: 설정 모듈 수명(SettingsSessionHost 멤버)이다 — 마지막 설정 패널을 닫아도(세션이 내려가도)
// 알림은 남는다(UE 알림은 SettingsEditor 모듈이 쥔다). 소멸 때 떠 있는 알림은 단추를 숨기고
// 사라지게 한다. 소유 스레드 전용이다.
//
// 사용 예(세션 쓰기 알림):
//   if (report.restartAdded) { restart.Notify(); }
class SettingsRestartNotice {
public:
    explicit SettingsRestartNotice(Allocator& allocator) noexcept;
    ~SettingsRestartNotice() noexcept;

    SettingsRestartNotice(const SettingsRestartNotice&) = delete;
    SettingsRestartNotice& operator=(const SettingsRestartNotice&) = delete;

    // 셸 서비스를 단다(모듈 Startup — 셸 모듈 수명, 없으면 null로 로그만).
    void SetShellServices(EditorNotifications* notifications,
                          ShellExtensions* extensions) noexcept {
        notifications_ = notifications;
        extensions_ = extensions;
    }

    // 재시작 알림을 띄운다(떠 있으면 아무 일도 없다). 알림 서비스가 없으면 Info 로그만 남긴다.
    void Notify() noexcept;

    // 셸 재시작을 요청한다(Restart Now — 절 머리 링크도 부른다). 오류: 셸 확장이 없음 NotReady,
    // ShellExtensions::RequestRestart의 오류(Warning을 남긴다).
    Result<void> RequestRestart() noexcept;

    // 띄운 재시작 알림 수다(시험 — 알림 서비스가 없어 로그만 남긴 것도 센다).
    uint32 Count() const noexcept {
        return count_;
    }

private:
    Allocator& allocator_;
    EditorNotifications* notifications_ = nullptr;
    ShellExtensions* extensions_ = nullptr;
    // 떠 있는 재시작 알림이다(UE NotificationPtr — 사라지면 다시 띄울 수 있다).
    WeakPtr<ui::NotificationItem> item_;
    uint32 count_ = 0;
};

} // namespace rocks::editor
