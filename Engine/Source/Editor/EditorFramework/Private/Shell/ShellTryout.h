#pragma once

#include "ShellSparksReload.h"
#include "ShellTryoutPlayRequests.h"
#include "ShellTryoutPreferences.h"
#include "TryoutPlayers.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <UiFramework/Application/Commands.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks {

class ModuleLoader;
class ProjectLayout;
class ProjectPluginSet;
class TextLiteral;
class TextService;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Application;
class NotificationItem;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellAssetSource;
class ShellExtensions;
class ShellLevels;
class ShellSceneConnection;
class ShellSceneRendering;
class ShellSparksDebug;
class ShellSparksSave;
class TryoutViewports;

// 셸 Tryout 재료다(Docs/Design/RocksStrata 35.13절 — ST10b3, UE PlayLevel.cpp
// RequestPlaySession·StartQueuedPlaySessionRequest·RequestEndPlayMap). 플레이어들(TryoutPlayers —
// 57.4절)과 엔진 묶음 참조(STD175 — 첫 Play 때 쥐고 소멸 때 놓는다), 주 창 명령
// 목록(`Strata.PlayWorld`의 Play·Stop·Toggle·Pause·Resume·Skip 매핑 — 35.14절)을 소유하고 레벨
// 세션을 관찰한다. Play·Stop은 표시만 하고 셸 프레임 갱신의 Tick이 시작·RunFrame·끝을
// 한다(STD179·STD180 — 셸 프레임 경계). Pause·Resume·Skip은 그 자리에서 한다(35.14절 3).
//
// 게임을 세우고 돌리고 끝내는 일은 플레이어가 한다. 이 객체는 편집 레벨을 떠서 넘기고, 명령과
// 요청, 알림, Sparks 반영, 에디터 패널이 보는 World를 맡는다.
//
// 사용(셸 RunWindows):
//   ShellTryout tryout(allocator, *args.modules, levels, notifications, args.settings, layout,
//                      plugins, &assetSource, {args.bootTryoutSettings, args.bootTryoutState},
//                      extensions);
//   extensions.AttachTryout(&tryout);
//   (void)tryout.Initialize(shellCommands.PlayWorld(), commands.Bindings());
//   ... 주 메뉴 조립: (void)tryout.AttachCommands(app);
//   ... 프레임 갱신 맨 앞: tryout.Tick();
//
// 수명: 로더·레벨·알림·소스는 이 객체보다 오래 산다(레벨 재료 뒤에 만들어 먼저 부순다). 소멸은
// 세션을 그 자리에서 끝내고(Shutdown) Tryout 설정 문맥과 엔진 묶음을 놓는다. UI 스레드(로더 스레드)
// 전용이다.
class ShellTryout final : public EditorLevelSessionListener,
                          public ShellTryoutState,
                          public ShellTryoutHost,
                          private ui::UiWindowSetListener {
public:
    // settings는 게임 시작 설명을 읽는 셸 설정 문맥이고(없으면 null — 기본 클래스·설정 없는 맵),
    // layout과 plugins(켜진 플러그인)는 액션 이름 폴더의 뿌리다(35장 35.15절 ST10f —
    // BuildGameStartConfig).
    // preview는 게임 미리보기 번역 서비스다(없으면 null — Tryout 게임 글은 에디터 UI 언어). 있으면
    // 시작 때 settings의 RegionAndLanguageSettings 미리보기 게임 언어로 언어를 고르고(settings가
    // 없거나 그 절이 등록되지 않았으면 원문 언어 — RunShell은 preview가 있으면 settings도 준다)
    // 세션 시작·프레임 동안 기본 공급자로 설치한다(Localization 8.4절 LZ3f3·LZ5e2).
    // assetSource는 셸 에디터 에셋 소스고(없으면 null — EngineAssets 없음), settingsBoot는 Tryout
    // 설정 문맥을 세우는 호스트 함수다(39장 STD218). extensions는 Tryout 확장을 읽는 등록부다.
    // scripts는 Sparks 프로그램 재료다(ScriptRuntime
    // 35장 32.93절 f-D1 — 비면 스크립트 없음). 모두 이 객체보다 오래 산다.
    ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                EditorNotifications& notifications, const config::ConfigContext* settings,
                const ProjectLayout& layout, const ProjectPluginSet& plugins,
                const ShellAssetSource* assetSource, ShellTryoutSettingsBoot settingsBoot,
                ShellExtensions& extensions, ShellTryoutScripts scripts = {},
                TextService* preview = nullptr) noexcept;
    ~ShellTryout() noexcept;

    ShellTryout(const ShellTryout&) = delete;
    ShellTryout& operator=(const ShellTryout&) = delete;

    // Sparks 저장 compile을 단다(없으면 null — Play가 소스를 훑는다). 이 객체보다 오래 살거나 먼저
    // null로 뗀다(ScriptRuntime 35장 32.97절 b-D8·b-D9, 32.98절 — compile 결과 반영·Play 대기).
    void SetSparksSave(ShellSparksSave* save) noexcept;

    // 다음 세션부터 쓸 게임 화면 재료를 단다(53.3절): scenes는 장면을 그리는 셸 서비스, viewports는
    // 화면을 끼울 자리다. 둘 다 이 객체보다 오래 산다. 달지 않으면 Tryout이 화면 없이 돈다.
    void SetScreen(ShellSceneRendering* scenes, TryoutViewports* viewports) noexcept;

    // 다음 세션부터 쓸 게임 UI의 재료를 단다(53.5a절). args.assets는 쓰지 않는다: 셸 장면 연결이
    // 레벨 재료보다 나중에 서므로 세션을 시작할 때 connection의 것을 쓴다(null이면 에셋 없이
    // 그린다). 셰이퍼도 connection의 것을 쓰고, 그것이 없을 때만 args.shaper다(글꼴 에셋 없이
    // 셸의 글꼴로 그린다). 모두 이 객체보다 오래 산다.
    void SetGameUi(const TryoutGameUiArgs& args, const ShellSceneConnection* connection) noexcept;

    // 게임 UI를 그릴 창 집합에 붙는다. 게임 화면이 든 창의 배치가 끝날 때마다 게임 UI를 그린다.
    // null로 떼고 나서 창 집합을 부순다. 오류: UiWindowSet::AddListener의 오류.
    Result<void> SetWindows(ui::UiWindowSet* windows) noexcept;

    // Play 방식과 새 창의 크기·자리를 저장할 곳을 단다. 달지 않으면(시험, 사람 없는 실행) 셸이
    // 끝날 때까지만 기억한다. 둘 다 이 객체보다 오래 산다.
    void AttachPreferences(config::ConfigContext& settings, platform::FileSystem& files) noexcept {
        preferences_.Attach(settings, files);
    }

    // 게임을 시작하기 바로 앞에 부를 함수다(UE FEditorDelegates::BeginPIE — Output Log 비우기).
    // 가리키는 것이 먼저 없어지면 빈 함수를 넣는다.
    void SetOnStarting(Delegate<void()> onStarting) noexcept {
        onStarting_ = Move(onStarting);
    }

    // 새 게임 창의 제목에 넣을 프로젝트 이름과 그래픽 backend 이름이다. 오류: 할당 실패.
    Result<void> SetWindowNames(StringView project, StringView backend) noexcept;

    // 주 플레이어의 새 게임 창이다(self-test·시험).
    TryoutGameWindow& GameWindow() noexcept {
        return players_.Primary().Window();
    }

    // 주 플레이어의 게임 화면이다(없으면 null — self-test).
    TryoutGameScreen* Screen() const noexcept {
        return players_.Primary().Screen();
    }

    // 함께 도는 플레이어들이다(self-test·시험).
    TryoutPlayers& Players() noexcept {
        return players_;
    }

    // Sparks 디버거 채널을 단다(없으면 null). 스크립트가 멈춰 있는 동안 Resume·Stop이 멈춘 실행에
    // 닿고, 채널 알림의 Stop이 이 Stop이다(Docs/Design/SparksDebugger.ko.md 7절 DB-D18). 이
    // 객체보다 오래 산다.
    void SetSparksDebug(ShellSparksDebug* debug) noexcept;
    // 단 채널이다(없으면 null — self-test).
    ShellSparksDebug* SparksDebug() const noexcept {
        return sparksDebug_;
    }

    // 세션의 스크립트가 디버거에 멈춰 있는지다. 이 사이 셸 프레임은 돌지 않고 Resume·Stop만 눌린다.
    bool IsScriptStopped() const noexcept;

    // 재시작이다(ScriptRuntime 35장 32.98절 c-D4 — Sparks 재시작 알림의 단추): 세션이 있으면
    // Stop하고 세션을 놓은 다음 Tick에 Play를 요청한다. 없으면 바로 Play다. 열린 재시작 알림은
    // 닫는다.
    void RequestRestart() noexcept;

    // Strata.PlayWorld 명령 목록을 만들고 레벨 세션 관찰을 시작한다(단축키는 bindings의 지금 값).
    // 셋· bindings는 이 객체보다 오래 산다. 두 번 부르면 AlreadyExists, 그 밖은 매핑·할당 오류다.
    Result<void> Initialize(const ui::CommandSet& playWorld,
                            const ui::BindingManager& bindings) noexcept;

    // 명령 목록을 app의 창 단위 명령으로 붙인다(주 메뉴 조립 때). 두 번 부르면 AlreadyExists,
    // Initialize 전이면 NotReady, 그 밖은 Application 오류다.
    // 단축키는 scope(레벨 탭 내용)가 보일 때만 듣는다(Docs/Design/RocksStrata 43.4.4절 STD394).
    Result<void> AttachCommands(ui::Application& app, const SharedPtr<ui::Element>& scope) noexcept;

    // Play다: 다음 Tick에 열린 레벨로, 마지막으로 고른 방식대로 세션을 시작한다(UE RepeatLastPlay).
    // CanPlay가 거짓이면 Info를 남기고 무시한다. simulate면 방식과 상관없이 레벨 viewport에서
    // 조종을 놓은 화면으로 시작하고 플레이어는 폰 없이 구경한다(54.6절).
    void RequestPlay(bool simulate = false) noexcept;
    // Simulate다(UE Simulate_Clicked): 세션이 없으면 조종을 놓은 화면으로 시작하고, 있으면 조종을
    // 놓는다. 할 수 없으면 무시한다.
    void Simulate() noexcept;
    // Simulate가 켜지는지다: 시작할 수 있거나 도는 게임의 조종을 놓을 수 있다.
    bool CanSimulate() const noexcept;
    // 방식을 골라 Play한다(UE PlayInViewport_Clicked·PlayInEditorFloating_Clicked). mode를 마지막
    // 방식으로 기억하고 시작한다. 이미 돌고 있으면 기억만 하고 세션을 끝낸다.
    void PlayIn(TryoutPlayMode mode) noexcept;
    // 시작하지 않고 방식만 바꾼다.
    void SetPlayMode(TryoutPlayMode mode) noexcept {
        preferences_.SetPlayMode(mode);
    }

    // 마지막으로 고른 방식이다.
    TryoutPlayMode PlayMode() const noexcept {
        return preferences_.Read().lastPlayMode;
    }

    // 다음 Play가 함께 띄우는 플레이어 수다(UE PlayNumberOfClients).
    int32 NumberOfPlayers() const noexcept {
        return preferences_.Read().numberOfPlayers;
    }

    // 1–TryoutMaxPlayers로 맞춰 저장한다. 도는 게임은 바뀌지 않는다.
    void SetNumberOfPlayers(int32 count) noexcept {
        preferences_.SetNumberOfPlayers(count);
    }

    // Stop이다: 세션에 끝내기를 표시한다(다음 Tick이 끝낸다 — UE RequestEndPlayMap).
    void RequestStop() noexcept;

    // 열린 레벨이 있고 세션·시작 요청이 없을 때 참이다(35.5절 1).
    bool CanPlay() const noexcept;
    // Running인 세션이 하나라도 있을 때 참이다.
    bool CanStop() const noexcept {
        return players_.IsRunning();
    }

    // Stop 명령이 켜지는지다: 세션이 Running이거나 Play가 저장 compile을 기다린다(32.101절 S1 —
    // 기다림도 Stop으로 끝낸다). 스크립트가 멈춰 있으면 시작하는 중에도 켜진다(첫 Awake의 정지).
    bool CanStopOrCancelWait() const noexcept {
        return CanStop() || playRequests_.IsWaiting() || IsScriptStopped();
    }
    // 도는 세션이 모두 pause인지다.
    bool IsPaused() const noexcept {
        return players_.IsPaused();
    }

    // 세션이 있는지다(Play 보임 — UE CanShowNonPlayWorldOnlyActions의 반대, GEditor->PlayWorld가
    // 있음). 편집 World 서비스 tick은 세션이 없을 때만 돈다(40-PeerRequests 40.19절 3).
    bool HasSession() const noexcept {
        return players_.HasSession();
    }

    // Pause·Resume·Toggle·Skip이다(35.14절 3 — 그 자리에서 한다, UE bDebugPauseExecution·
    // bDebugFrameStepExecution). 할 수 없으면 Info를 남기고 무시한다. Skip은 다음 셸 프레임의
    // RunFrame 하나가 정확히 한 tick을 돈다. RunFrame 안에서 불리면(Busy) Warning이다.
    void Pause() noexcept;
    void Resume() noexcept;
    void TogglePause() noexcept;
    void Skip() noexcept;

    // 도는 게임의 조종을 놓거나 다시 잡는다(54.5절 — UE RequestToggleBetweenPIEandSIE). 다음 셸
    // 프레임의 게임 프레임 뒤에 바꾼다. 할 수 없으면 무시한다.
    void RequestPossessEject() noexcept;
    // 지금 놓거나 잡을 수 있는지다(레벨 viewport에서 돌고 스크립트가 멈춰 있지 않음).
    bool CanPossessEject() const noexcept;
    // 놓은 조종을 지금 다시 잡을 수 있는지다. 이때는 Play 명령도 다시 잡는다(54.5절 9).
    bool CanPossess() const noexcept {
        return CanPossessEject() && IsEjected();
    }

    // 조종을 놓은 상태인지다.
    bool IsEjected() const noexcept {
        return players_.Primary().IsEjected();
    }

    // 셸 프레임 한 번이다(프레임 갱신 맨 앞): 시작 요청 처리 → 세션 Step → 끝난 세션 놓기.
    // 재진입(Tryout 프레임 안에서 셸 펌프가 다시 부름)은 Error 로그 뒤 건너뛴다(STD180 5).
    void Tick() noexcept;

    // 셸이 쉬지 않고 프레임을 돌아야 하는지다(세션·시작 요청이 있을 때 — 백그라운드 갱신이 참을
    // 돌려 유휴 대기를 짧게 한다, 35.13절 9). 그리는 것이 없어도 RunFrame이 실제 시간으로 돈다.
    bool NeedsFrames() const noexcept {
        return HasSession() || playRequests_.IsRequested();
    }

    // ShellTryoutState다(36.3절 16 — 세션이나 시작 요청이 있음, NeedsFrames와 같다).
    bool IsTryoutInProgress() const noexcept override {
        return NeedsFrames();
    }

    Optional<TryoutShownView> ShownView() const noexcept override {
        const TryoutGameScreen* const screen = Screen();
        return screen != nullptr ? screen->ShownView() : Optional<TryoutShownView>();
    }

    bool IsTryoutRunning() const noexcept override {
        return HasSession();
    }

    MulticastDelegate<void()>* OnChanged() const noexcept override {
        return &changed_;
    }

    // ShellTryoutHost다. 주 플레이어의 게임에서 돈다.
    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override {
        return players_.Primary().RunInSession(run);
    }

    Result<void> RunInEverySession(
        const Delegate<void(Engine&, const ShellTryoutSession&)>& run) noexcept override {
        return players_.RunInEverySession(run);
    }

    // 창 집합의 입력 단계나 프레임 갱신에서 부른다. 창의 그리기 목록을 만드는 동안 부르면 이미 쌓은
    // 게임 UI의 텍스처가 제출 전에 사라진다.
    bool EndSessionOf(uint64 extension) noexcept override;

    // 주 플레이어의 세션이다(없으면 null — self-test).
    TryoutSession* Session() const noexcept {
        return players_.Primary().Session();
    }

    // Outliner와 Inspector가 보는 World다(54장 STD371 — 도는 동안 게임 World, 아니면 편집 World).
    EditorWorldView& PanelWorld() noexcept {
        return panelWorld_;
    }

    // 지금 세션의 Tryout 설정 문맥이다(세션이 없거나 boot 함수가 없으면 null — self-test가 Tryout
    // Engine 문맥과 비교한다).
    config::ConfigContext* TryoutSettings() const noexcept {
        return players_.Primary().Settings();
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
    // ui::UiWindowSetListener
    void OnWindowArranged(ui::UiWindow& window, ui::UiDrawBuffer& buffer) noexcept override;
    void OnTexturesUploaded(uint64 beforeUpload) noexcept override;
    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(ui::UiWindow& window) noexcept override;

    // Tick 본문이다(재진입 마커 안).
    void TickSession() noexcept;
    // 세션이 없는 셸 프레임의 PendingWork 결과 적용이다(35.6절 — Engine이 없으면 셸 몫).
    void ApplyPendingWork() noexcept;
    // 시작 요청을 처리한다(35.13절 3). 실패는 원인 로그 뒤 알림 하나다.
    void StartSession() noexcept;
    // 편집 레벨을 게임에 넘길 본문으로 뜬다. 열린 끌기는 취소한다.
    Result<void> CopyLevel(TryoutLevelBody& body) noexcept;
    // 게임이 올라갈 엔진 모듈 묶음을 올린다(한 번 올리면 셸이 끝날 때까지 쥔다).
    Result<void> HoldEngineGroup() noexcept;
    // 시작 실패 알림이다(Show Log).
    void NotifyStartFailed(ErrorCode error) noexcept;
    // Sparks 경고 알림이다(Show Log — detail은 부제, ShellTryoutSparks의 알림 함수 — state는 이
    // 객체).
    static void NotifySparks(const TextLiteral& text, StringView detail, void* state) noexcept;
    // Sparks 반영 알림이다(ShellSparksReload의 알림 함수 — 실패면 Show Log, 재시작이면 단추·남음).
    static void NotifySparksReload(const SparksReloadNotice& notice, void* state) noexcept;
    // 저장 compile이 끝났으면 반영한다(32.98절 c-D2 — Tryout 설정 lane 안).
    void ApplySparksCompile() noexcept;
    // Play 요청을 처리한다(c-D5 — 저장 compile이 dirty면 지금 판정하고 기다린다, 기다림은 알림
    // 하나).
    void TickPlayRequest() noexcept;
    // 기다림 알림을 닫는다(시작·Stop).
    void CloseWaitNotice() noexcept;
    // 열린 재시작 알림을 닫는다(재시작·세션 시작·세션 놓기 — 32.101절 S2).
    void CloseRestartNotice() noexcept;
    // 놓은 세션의 알림과 요청을 정리한다.
    void ForgetSession() noexcept;
    // 새 플레이어의 World를 패널이 고를 수 있게 더한다.
    void ShowPlayersInPanels() noexcept;
    // 새 게임 창의 제목이다(UE GeneratePIEViewportWindowTitle). 플레이어가 여럿이면 0부터 센 번호를
    // 넣는다. 하나면 number가 비었다.
    Text MakeWindowTitle(const Optional<int32>& number) const noexcept;
    // pause를 바꾼다(Pause·Resume 공용).
    void SetPaused(bool paused) noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    ShellLevels& levels_;
    EditorNotifications& notifications_;
    TextService* preview_ = nullptr;
    const config::ConfigContext* settings_ = nullptr;
    SharedPtr<ui::CommandList> commands_;
    WeakPtr<ui::Application*> app_;
    // Sparks 저장 compile이다(없으면 null — b-D8).
    ShellSparksSave* sparksSave_ = nullptr;
    // Sparks 디버거 채널이다(없으면 null).
    ShellSparksDebug* sparksDebug_ = nullptr;
    // 저장 compile 반영·표시다(32.98절 — 세션 ScriptSession의 관찰자가 가리키므로 플레이어보다
    // 먼저 선언해 나중에 부순다).
    ShellSparksReload sparksReload_;
    // 본 저장 compile 수다(늘면 반영 — c-D2).
    uint32 seenSparksCompiles_ = 0;
    // 열린 재시작 알림이다(하나만 — c-D4).
    WeakPtr<ui::NotificationItem> restartNotice_;
    // 열린 Sparks 실패 알림이다(새 실패가 바꾼다 — 32.101절 N3).
    WeakPtr<ui::NotificationItem> failureNotice_;
    // Play가 저장 compile을 기다리는 알림이다(32.101절 S1).
    WeakPtr<ui::NotificationItem> waitNotice_;
    ShellTryoutPreferences preferences_;
    Delegate<void()> onStarting_;
    String projectName_;
    String backendName_;
    // 게임 화면의 셸 재료다.
    TryoutGameScreenArgs screenArgs_{};
    const ShellSceneConnection* sceneConnection_ = nullptr;
    ui::UiWindowSet* windows_ = nullptr;
    TryoutActivity activity_;
    TryoutPlayers players_;
    // 도는 게임의 World와 편집 World 가운데 패널에 보일 것을 고른다.
    EditorWorldView panelWorld_;
    double fixedFrameDeltaSeconds_ = 0.0;
    // Play 요청·저장 compile 대기·재시작이다(c-D4·c-D5).
    ShellTryoutPlayRequests playRequests_;
    bool engineGroupHeld_ = false;
    bool listening_ = false;
    // 다음 Tick 끝에 조종을 놓거나 잡는다.
    bool possessEjectRequested_ = false;
    // 마지막으로 받은 시작 요청이 Simulate다(재시작도 따른다).
    bool simulate_ = false;
    // 이번 Tick 끝에 처음부터 놓은 화면으로 바꾼다.
    bool ejectOnStart_ = false;
    bool reentryReported_ = false;
    bool pendingWorkFailing_ = false;
    // 마지막으로 알린 IsTryoutInProgress 값이다.
    bool reportedInProgress_ = false;
    // 듣는 쪽은 상태를 const로 받는다(ShellTryoutState).
    mutable MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor
