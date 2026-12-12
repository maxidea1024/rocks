#pragma once

#include "SettingsNotices.h"
#include "SettingsRestartNotice.h"
#include "SettingsSession.h"
#include "SettingsTypes.h"

#include <Core/Memory/UniquePtr.h>

namespace rocks::editor {

// 설정 세션의 수명이다(Docs/Design/RocksStrata 31장 STD139·세부 11). 첫 설정 패널이 Acquire하면
// 형식 등록부를 로더에 붙이고 세션을 시작한다. 패널마다 참조를 세고 마지막 Release에 세션 → 형식
// 등록부 순으로 내린다. 셸 스레드(로더 스레드) 전용이다.
//
// 사용 예(설정 패널 내용 함수):
//   auto session = host.Acquire(context.settings, context.modules);
//   if (!session) { ... 안내 글자 ... }
//   ... 패널이 닫힐 때 host.Release();
class SettingsSessionHost {
public:
    // overrides·files는 이 객체보다 오래 산다.
    SettingsSessionHost(Allocator& allocator, const SettingsSections& overrides,
                        platform::FileSystem& files) noexcept;
    ~SettingsSessionHost() noexcept;

    SettingsSessionHost(const SettingsSessionHost&) = delete;
    SettingsSessionHost& operator=(const SettingsSessionHost&) = delete;

    // 세션을 하나 더 쥔다(없으면 만든다). settings·modules는 셸 재료(PanelContext)다. 오류: 둘 중
    // 하나가 없음 NotFound(Warning), 형식 등록부 붙이기·세션 시작의 오류(그때 아무것도 남지
    // 않는다).
    Result<SettingsSession*> Acquire(config::ConfigContext* settings,
                                     ModuleLoader* modules) noexcept;

    // Acquire 하나를 놓는다. 0이 되면 세션과 형식 등록부를 내린다. 쥔 것이 없으면 할 일이 없다.
    void Release() noexcept;

    // 남은 세션을 내린다(모듈 Shutdown — 참조 수와 무관하다).
    void Shutdown() noexcept;

    SettingsSession* Session() const noexcept {
        return session_.Get();
    }

    uint32 Users() const noexcept {
        return users_;
    }

    // 쓰기 알림(SettingsNotices)이 쓸 셸 서비스를 단다(모듈 Startup — 셸 모듈 수명, 없으면 null로
    // 로그만). 다음에 만드는 세션부터 쓴다.
    void SetShellServices(EditorNotifications* notifications,
                          ShellExtensions* extensions) noexcept {
        notifications_ = notifications;
        restart_.SetShellServices(notifications, extensions);
    }

    // 세션의 쓰기 알림이다(세션이 없으면 null).
    SettingsNotices* Notices() const noexcept {
        return notices_.Get();
    }

private:
    Allocator& allocator_;
    const SettingsSections& overrides_;
    platform::FileSystem& files_;
    // 세션보다 먼저 선언한다(세션이 먼저 부서진다 — Shutdown이 순서를 지킨다).
    UniquePtr<SettingsTypes> types_;
    UniquePtr<SettingsSession> session_;
    // 재시작 알림은 모듈 수명이다(세션이 내려가도 남는다 — 31장 세부 14 c3). 쓰기 알림보다 먼저
    // 선언한다(쓰기 알림이 참조한다).
    SettingsRestartNotice restart_;
    // 세션 대리자를 쥐므로 세션보다 먼저 부서진다(Shutdown이 순서를 지킨다).
    UniquePtr<SettingsNotices> notices_;
    EditorNotifications* notifications_ = nullptr;
    uint32 users_ = 0;
};

} // namespace rocks::editor
