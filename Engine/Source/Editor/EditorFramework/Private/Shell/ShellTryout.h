#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Gameplay/GameStartConfig.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

class ModuleLoader;
class ProjectLayout;
class TextService;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Application;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellLevels;

// 셸 Tryout 재료다(Docs/Design/RocksStrata 35.13절 — ST10b3, UE PlayLevel.cpp
// RequestPlaySession·StartQueuedPlaySessionRequest·RequestEndPlayMap). Tryout 세션 하나(ST10d 전)와
// 엔진 묶음 참조(STD175 — 첫 Play 때 쥐고 소멸 때 놓는다), 주 창 명령 목록(`Strata.PlayWorld`의
// Play·Stop·Toggle·Pause·Resume·Skip 매핑 — 35.14절)을 소유하고 레벨 세션을 관찰한다. Play·Stop은
// 표시만 하고 셸 프레임 갱신의 Tick이 시작·RunFrame·끝을 한다(STD179·STD180 — 셸 프레임 경계).
// Pause·Resume·Skip은 그 자리에서 한다(35.14절 3).
//
// 사용(셸 RunWindows):
//   ShellTryout tryout(allocator, *args.modules, levels, notifications, args.settings, layout);
//   (void)tryout.Initialize(shellCommands.PlayWorld(), commands.Bindings());
//   ... 주 메뉴 조립: (void)tryout.AttachCommands(app);
//   ... 프레임 갱신 맨 앞: tryout.Tick();
//
// 수명: 로더·레벨·알림은 이 객체보다 오래 산다(레벨 재료 뒤에 만들어 먼저 부순다). 소멸은 세션을
// 그 자리에서 끝내고(Shutdown) 엔진 묶음을 놓는다. UI 스레드(로더 스레드) 전용이다.
class ShellTryout final : public EditorLevelSessionListener, public ShellTryoutState {
public:
    // settings는 게임 시작 설명을 읽는 셸 설정 문맥이고(없으면 null — 기본 클래스·설정 없는 맵),
    // layout은 액션 이름 폴더의 엔진·프로젝트 뿌리다(35장 35.15절 ST10f — BuildGameStartConfig).
    // preview는 게임 미리보기 번역 서비스다(없으면 null — Tryout 게임 글은 에디터 UI 언어). 있으면
    // 시작 때 internationalization.preview_culture로 언어를 고르고(설정 snapshot이 이 스레드에
    // 묶여 있어야 한다) 세션 시작·프레임 동안 기본 공급자로 설치한다(Localization 8.4절 LZ3f3).
    // 모두 이 객체보다 오래 산다.
    ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                EditorNotifications& notifications, const config::ConfigContext* settings,
                const ProjectLayout& layout, TextService* preview = nullptr) noexcept;
    ~ShellTryout() noexcept;

    ShellTryout(const ShellTryout&) = delete;
    ShellTryout& operator=(const ShellTryout&) = delete;

    // Strata.PlayWorld 명령 목록을 만들고 레벨 세션 관찰을 시작한다(단축키는 bindings의 지금 값).
    // 셋· bindings는 이 객체보다 오래 산다. 두 번 부르면 AlreadyExists, 그 밖은 매핑·할당 오류다.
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
    // 세션이 Running이고 pause인지다.
    bool IsPaused() const noexcept;

    // Pause·Resume·Toggle·Skip이다(35.14절 3 — 그 자리에서 한다, UE bDebugPauseExecution·
    // bDebugFrameStepExecution). 할 수 없으면 Info를 남기고 무시한다. Skip은 다음 셸 프레임의
    // RunFrame 하나가 정확히 한 tick을 돈다. RunFrame 안에서 불리면(Busy) Warning이다.
    void Pause() noexcept;
    void Resume() noexcept;
    void TogglePause() noexcept;
    void Skip() noexcept;

    // 셸 프레임 한 번이다(프레임 갱신 맨 앞): 시작 요청 처리 → 세션 Step → 끝난 세션 놓기.
    // 재진입(Tryout 프레임 안에서 셸 펌프가 다시 부름)은 Error 로그 뒤 건너뛴다(STD180 5).
    void Tick() noexcept;

    // 셸이 쉬지 않고 프레임을 돌아야 하는지다(세션·시작 요청이 있을 때 — 백그라운드 갱신이 참을
    // 돌려 유휴 대기를 짧게 한다, 35.13절 9). 그리는 것이 없어도 RunFrame이 실제 시간으로 돈다.
    bool NeedsFrames() const noexcept {
        return session_ || playRequested_;
    }

    // ShellTryoutState다(36.3절 16 — 세션이나 시작 요청이 있음, NeedsFrames와 같다).
    bool IsTryoutInProgress() const noexcept override {
        return NeedsFrames();
    }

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
    // Tick 본문이다(재진입 표지 안).
    void TickSession() noexcept;
    // 세션이 없는 셸 프레임의 PendingWork 결과 적용이다(35.6절 — Engine이 없으면 셸 몫).
    void ApplyPendingWork() noexcept;
    // 시작 요청을 처리한다(35.13절 3). 실패는 원인 로그 뒤 알림 하나다.
    void StartSession() noexcept;
    // 시작 실패 알림이다(Show Log).
    void NotifyStartFailed(ErrorCode error) noexcept;
    // pause를 바꾼다(Pause·Resume 공용).
    void SetPaused(bool paused) noexcept;
    // 세션이 있는지다(Play 보임 — UE CanShowNonPlayWorldOnlyActions의 반대).
    bool HasSession() const noexcept {
        return static_cast<bool>(session_);
    }

    Allocator& allocator_;
    ModuleLoader& modules_;
    ShellLevels& levels_;
    EditorNotifications& notifications_;
    TextService* preview_ = nullptr;
    const config::ConfigContext* settings_ = nullptr;
    const ProjectLayout& layout_;
    SharedPtr<ui::CommandList> commands_;
    WeakPtr<ui::Application*> app_;
    // 세션의 게임 시작 설명이다(35.15절 — GameInstanceClient가 그 문자열을 가리키므로 session_보다
    // 먼저 선언해 나중에 부순다. 시작마다 세션이 없을 때 새로 만든다).
    UniquePtr<GameStartConfig> start_;
    UniquePtr<TryoutSession> session_;
    double fixedFrameDeltaSeconds_ = 0.0;
    uint32 nextSessionId_ = 1;
    bool playRequested_ = false;
    bool engineGroupHeld_ = false;
    bool listening_ = false;
    bool ticking_ = false;
    bool reentryReported_ = false;
    bool pendingWorkFailing_ = false;
};

} // namespace rocks::editor
