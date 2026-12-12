#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::ui {

class Application;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellLevels;

// 셸 Tryout 재료다(Docs/Design/RocksStrata 35.13절 — ST10b3, UE PlayLevel.cpp
// RequestPlaySession·StartQueuedPlaySessionRequest·RequestEndPlayMap). Tryout 세션 하나(ST10d 전)와
// 엔진 묶음 참조(STD175 — 첫 Play 때 쥐고 소멸 때 놓는다), 주 창 명령 목록(`Strata.PlayWorld`의
// Play·Stop 매핑)을 소유하고 레벨 세션을 관찰한다. Play·Stop은 표시만 하고 셸 프레임 갱신의
// Tick이 시작·RunFrame·끝을 한다(STD179·STD180 — 셸 프레임 경계).
//
// 사용(셸 RunWindows):
//   ShellTryout tryout(allocator, *args.modules, levels, notifications);
//   (void)tryout.Initialize(shellCommands.PlayWorld(), commands.Bindings());
//   ... 주 메뉴 조립: (void)tryout.AttachCommands(app);
//   ... 프레임 갱신 맨 앞: tryout.Tick();
//
// 수명: 로더·레벨·알림은 이 객체보다 오래 산다(레벨 재료 뒤에 만들어 먼저 부순다). 소멸은 세션을
// 그 자리에서 끝내고(Shutdown) 엔진 묶음을 놓는다. UI 스레드(로더 스레드) 전용이다.
class ShellTryout final : public EditorLevelSessionListener {
public:
    ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                EditorNotifications& notifications) noexcept;
    ~ShellTryout() noexcept;

    ShellTryout(const ShellTryout&) = delete;
    ShellTryout& operator=(const ShellTryout&) = delete;

    // Play·Stop 명령 목록을 만들고 레벨 세션 관찰을 시작한다(단축키는 bindings의 지금 값). 셋·
    // bindings는 이 객체보다 오래 산다. 두 번 부르면 AlreadyExists, 그 밖은 매핑·할당 오류다.
    Result<void> Initialize(const ui::CommandSet& playWorld,
                            const ui::BindingManager& bindings) noexcept;

    // 명령 목록을 app의 창 단위 명령으로 붙인다(주 메뉴 조립 때). 두 번 부르면 AlreadyExists,
    // Initialize 전이면 NotReady, 그 밖은 Application 오류다.
    Result<void> AttachCommands(ui::Application& app) noexcept;

    // Play다: 다음 Tick에 열린 레벨로 세션을 시작한다(UE RequestPlaySession). CanPlay가 거짓이면
    // Info를 남기고 무시한다.
    void RequestPlay() noexcept;
    // Stop이다: 세션에 끝내기를 표시한다(다음 Tick이 끝낸다 — UE RequestEndPlayMap).
    void RequestStop() noexcept;

    // 열린 레벨이 있고 세션·시작 요청이 없을 때 참이다(35.5절 1).
    bool CanPlay() const noexcept;
    // 세션이 Running일 때 참이다.
    bool CanStop() const noexcept;

    // 셸 프레임 한 번이다(프레임 갱신 맨 앞): 시작 요청 처리 → 세션 Step → 끝난 세션 놓기.
    void Tick() noexcept;

    // 지금 세션이다(없으면 null — self-test).
    TryoutSession* Session() const noexcept {
        return session_.Get();
    }

    // 다음 세션의 고정 프레임 delta다(self-test — 0이면 실제 시간, STD180).
    void SetFixedFrameDelta(double seconds) noexcept {
        fixedFrameDeltaSeconds_ = seconds;
    }

    // 창 단위 명령 목록이다(주 툴바 채우기 문맥 — Initialize 전이면 null).
    SharedPtr<const ui::CommandList> CommandList() const noexcept {
        return commands_;
    }

    // 다른 레벨 열기·닫기는 세션을 끝낸다(35.5절 6 — 다음 Tick).
    void OnLevelChanged(EditorLevelSession& session) noexcept override;

private:
    // 시작 요청을 처리한다(35.13절 3). 실패는 원인 로그 뒤 알림 하나다.
    void StartSession() noexcept;
    // 시작 실패 알림이다(Show Log).
    void NotifyStartFailed(ErrorCode error) noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    ShellLevels& levels_;
    EditorNotifications& notifications_;
    SharedPtr<ui::CommandList> commands_;
    WeakPtr<ui::Application*> app_;
    UniquePtr<TryoutSession> session_;
    double fixedFrameDeltaSeconds_ = 0.0;
    uint32 nextSessionId_ = 1;
    bool playRequested_ = false;
    bool engineGroupHeld_ = false;
    bool listening_ = false;
};

} // namespace rocks::editor
