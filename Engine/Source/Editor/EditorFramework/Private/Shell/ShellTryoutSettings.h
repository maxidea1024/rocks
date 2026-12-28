#pragma once

#include <EditorShellApi/EditorShell.h>
#include <Config/CVarAccess.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks {

class HostSettings;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// Tryout 설정 문맥을 세우는 호스트 함수다(EditorShellArgs::bootTryoutSettings·bootTryoutState —
// 39장 STD218). boot가 null이면 Tryout 설정 문맥이 없다.
struct ShellTryoutSettingsBoot {
    bool (*boot)(HostSettings& settings, Span<const ShellSettingAssignment> assignments,
                 void* state) noexcept = nullptr;
    void* state = nullptr;
};

// Tryout 설정 문맥이다(Docs/Design/RocksStrata 39.3절 4 ES4b 세부 2–4, STD218). 호스트 boot 함수가
// 있으면 Play마다 둘째 HostSettings(processDefault 거짓)를 셸 snapshot 묶음 안에서 띄우고, Tryout
// Engine 호출을 그 문맥의 lane 묶음(cvar::ContextLaneBinding) 안에서 부른다 — 범위 안 Tryout
// 게시(Engine 프레임 Sync·동적 등록)는 바로 보이고 범위가 끝나면 셸 스레드는 셸 문맥으로 돌아온다.
// TryoutPlayer가 세션과 함께 쥐고 세션을 부순 뒤 놓는다(Engine이 문맥을 빌린다).
//
// 사용 예:
//   if (!settings.Boot()) { NotifyStartFailed(ErrorCode::DependencyFailed); return; }
//   settings.Run([&]() noexcept { session.Start(Move(args), Move(body)); });
//   session.Reset();
//   settings.Release();
//
// 수명: 셸 설정 문맥(shellSettings)보다 먼저 없어진다. 스레드: 셸 스레드(두 문맥의 소유
// 스레드)에서만 쓴다.
class ShellTryoutSettings {
public:
    ShellTryoutSettings(Allocator& allocator, const config::ConfigContext* shellSettings,
                        ShellTryoutSettingsBoot boot) noexcept;
    ~ShellTryoutSettings();

    ShellTryoutSettings(const ShellTryoutSettings&) = delete;
    ShellTryoutSettings& operator=(const ShellTryoutSettings&) = delete;

    // 새 Tryout 문맥을 띄운다(앞 문맥은 놓는다). boot 함수가 없으면 Info, 셸 설정 문맥이 없으면
    // Error(호스트 구성 오류 — 셸 snapshot 묶음 없이 boot하면 셸 스레드가 Tryout 문맥에 묶인다) 뒤
    // 문맥 없이 참이다. 만들기·boot 실패는 거짓이다(원인 Error는 여기나 HostSettings가 남긴다).
    // assignments는 봉인 전에 넣을 Session 층 대입이다(ScriptRuntime 35장 32.93절 f-D1 — 부팅 값
    // `script.program_file`). 문맥이 없으면 쓰이지 않는다(호출자가 Context()로 본다).
    bool Boot(Span<const ShellSettingAssignment> assignments = {}) noexcept;
    // Tryout 문맥을 놓는다(Engine이 먼저 없어져야 한다).
    void Release() noexcept;

    // 지금 Tryout 문맥이다(없으면 null).
    config::ConfigContext* Context() const noexcept;

    // Tryout 문맥이 있으면 그 lane 묶음 안에서, 없으면 그대로 fn을 부른다.
    template <class Fn>
    void Run(Fn&& fn) const noexcept {
        config::ConfigContext* context = Context();
        if (context == nullptr) {
            fn();
            return;
        }

        const cvar::ContextLaneBinding lane{*context};
        fn();
    }

private:
    Allocator& allocator_;
    const config::ConfigContext* shellSettings_ = nullptr;
    ShellTryoutSettingsBoot boot_{};
    UniquePtr<HostSettings> settings_;
};

} // namespace rocks::editor
