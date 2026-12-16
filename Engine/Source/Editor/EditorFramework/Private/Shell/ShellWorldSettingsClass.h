#pragma once

#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Object/TypeRegistry.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::editor {

class EditorNotifications;

// 셸이 쓰는 프로젝트 WorldSettings 클래스다(Docs/Design/RocksStrata 41.3절 4 — UE Project Settings
// `WorldSettingsClassName`). 셸 시작 때 한 번 설정 문맥의 WorldClassesSettings를 World 공용 함수
// ResolveWorldSettingsClass로 풀어 에셋 세션(새 레벨)과 레벨 세션(편집 World 수리·CreateLevel)의
// `worldSettingsType`에 넣는다.
//
// 사용 예(셸 — 타입 세션 시작 뒤, 에셋·레벨 세션을 열기 전):
//   ShellWorldSettingsClass worldSettings(allocator);
//   worldSettings.Resolve(types, settings);
//   config.worldSettingsType = worldSettings.Type();
//   ... 알림 목록이 창에 붙은 뒤
//   worldSettings.NotifyIfFailed(notifications);
//
// 실패 규칙(41.2절 D3 — UE LoadEngineClass와 같다): 풀지 못하면 원인 Error 로그 뒤 WorldSettings를
// 쓰고 NotifyIfFailed가 오류 알림을 띄운다. 런타임 Engine은 시작이 실패하지만(ERD134) 편집기는 그
// 설정을 고치는 곳이라 멈추지 않는다. 설정 문맥이 없거나 그 절을 등록하지 않은 호스트, 빈 값은
// WorldSettings다(실패 아님). UI 스레드 전용이다.
class ShellWorldSettingsClass final {
public:
    explicit ShellWorldSettingsClass(Allocator& allocator) noexcept;

    ShellWorldSettingsClass(const ShellWorldSettingsClass&) = delete;
    ShellWorldSettingsClass& operator=(const ShellWorldSettingsClass&) = delete;

    // types의 클래스로 settings(null 가능)의 프로젝트 값을 푼다. 다시 부르면 다시 푼다.
    void Resolve(TypeRegistry& types, const config::ConfigContext* settings) noexcept;

    // 쓸 클래스다(Resolve 전·실패면 WorldSettings).
    TypeId Type() const noexcept {
        return type_;
    }

    // 마지막 Resolve가 실패했는지다.
    bool Failed() const noexcept {
        return failure_ != ErrorCode::None;
    }

    // 마지막 Resolve가 실패했으면 셸 알림을 하나 띄운다(Output Log 링크 포함). 알림 목록이 창에
    // 붙은 뒤 부른다. Resolve 한 번에 한 번만 띄운다.
    void NotifyIfFailed(EditorNotifications& notifications) noexcept;

private:
    Allocator& allocator_;
    TypeId type_{};
    String name_;
    ErrorCode failure_ = ErrorCode::None;
    bool notified_ = false;
};

} // namespace rocks::editor
