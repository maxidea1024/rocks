#pragma once

#include "ShellSparksReload.h"
#include "ShellTryoutExtensions.h"
#include "ShellTryoutPlayRequests.h"
#include "ShellTryoutPreferences.h"
#include "ShellTryoutSettings.h"
#include "ShellTryoutSparks.h"
#include "../Tryout/TryoutGameScreen.h"
#include "../Tryout/TryoutGameWindow.h"
#include "../Tryout/TryoutWorldSource.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <Gameplay/GameStartConfig.h>
#include <UiFramework/Application/Commands.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks {

class ModuleLoader;
class ProjectLayout;
class ProjectPluginSet;
class TextContextProviderScope;
class TextLiteral;
class TextService;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::cvar {

class ContextLaneBinding;

} // namespace rocks::cvar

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
// RequestPlaySession·StartQueuedPlaySessionRequest·RequestEndPlayMap). Tryout 세션 하나(ST10d 전)와
// 엔진 묶음 참조(STD175 — 첫 Play 때 쥐고 소멸 때 놓는다), 주 창 명령 목록(`Strata.PlayWorld`의
// Play·Stop·Toggle·Pause·Resume·Skip 매핑 — 35.14절)을 소유하고 레벨 세션을 관찰한다. Play·Stop은
// 표시만 하고 셸 프레임 갱신의 Tick이 시작·RunFrame·끝을 한다(STD179·STD180 — 셸 프레임 경계).
// Pause·Resume·Skip은 그 자리에서 한다(35.14절 3).
//
// Tryout 설정 문맥(39장 STD218 — ES4b, ShellTryoutSettings): 호스트 boot 함수가 있으면 Play마다
// 둘째 HostSettings를 세워 세션과 같이 쥐고 세션 뒤에 놓는다. Tryout Engine 호출은 그 문맥의 lane
// 묶음 안에서 돌고 끝나면 셸 스레드는 셸 묶음으로 돌아온다. 그 문맥이 있고 에디터 에셋 소스가 돌면
// Tryout Engine에 EngineAssets를 넣는다(39.3절 4). 기능 모듈이 등록한 Tryout 확장
// (ShellExtensions::RegisterTryoutExtension)의 Subsystem도 넣고 세션의 시작과 끝을 그 확장에
// 알린다(Docs/Design/AudioSystem 3.60c.3절).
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
                          private EditDocumentGate,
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
    // 그린다). 모두 이 객체보다 오래 산다.
    void SetGameUi(const TryoutGameUiArgs& args, const ShellSceneConnection* connection) noexcept;

    // 게임 UI를 그릴 창 집합에 붙는다. 게임 화면이 든 창의 배치가 끝날 때마다 게임 UI를 그린다.
    // null로 떼고 나서 창 집합을 부순다. 오류: UiWindowSet::AddListener의 오류.
    Result<void> SetWindows(ui::UiWindowSet* windows) noexcept;

    // Play 방식과 새 창의 크기·자리를 저장할 곳을 단다. 달지 않으면(시험, 사람 없는 실행) 셸이
    // 끝날 때까지만 기억한다. 둘 다 이 객체보다 오래 산다.
    void AttachPreferences(config::ConfigContext& settings, platform::FileSystem& files) noexcept {
        preferences_.Attach(settings, files);
    }

    // 새 게임 창의 제목에 넣을 프로젝트 이름과 그래픽 backend 이름이다. 오류: 할당 실패.
    Result<void> SetWindowNames(StringView project, StringView backend) noexcept;

    // 새 게임 창이다(self-test·시험).
    TryoutGameWindow& GameWindow() noexcept {
        return gameWindow_;
    }

    // 지금 세션의 게임 화면이다(없으면 null — self-test).
    TryoutGameScreen* Screen() const noexcept {
        return screen_.Get();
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
    Result<void> AttachCommands(ui::Application& app) noexcept;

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

    // Stop이다: 세션에 끝내기를 표시한다(다음 Tick이 끝낸다 — UE RequestEndPlayMap).
    void RequestStop() noexcept;

    // 열린 레벨이 있고 세션·시작 요청이 없을 때 참이다(35.5절 1).
    bool CanPlay() const noexcept;
    // 세션이 Running일 때 참이다.
    bool CanStop() const noexcept;
    // Stop 명령이 켜지는지다: 세션이 Running이거나 Play가 저장 compile을 기다린다(32.101절 S1 —
    // 기다림도 Stop으로 끝낸다). 스크립트가 멈춰 있으면 시작하는 중에도 켜진다(첫 Awake의 정지).
    bool CanStopOrCancelWait() const noexcept {
        return CanStop() || playRequests_.IsWaiting() || IsScriptStopped();
    }
    // 세션이 Running이고 pause인지다.
    bool IsPaused() const noexcept;
    // 세션이 있는지다(Play 보임 — UE CanShowNonPlayWorldOnlyActions의 반대, GEditor->PlayWorld가
    // 있음). 편집 World 서비스 tick은 세션이 없을 때만 돈다(40-PeerRequests 40.19절 3).
    bool HasSession() const noexcept {
        return static_cast<bool>(session_);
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
    // 놓은 조종을 지금 다시 잡을 수 있는지다. 이때는 Play 명령도 다시 잡는다(54.5절 8).
    bool CanPossess() const noexcept {
        return CanPossessEject() && IsEjected();
    }

    // 조종을 놓은 상태인지다.
    bool IsEjected() const noexcept {
        return screen_ && screen_->IsEjected();
    }

    // 셸 프레임 한 번이다(프레임 갱신 맨 앞): 시작 요청 처리 → 세션 Step → 끝난 세션 놓기.
    // 재진입(Tryout 프레임 안에서 셸 펌프가 다시 부름)은 Error 로그 뒤 건너뛴다(STD180 5).
    void Tick() noexcept;

    // 셸이 쉬지 않고 프레임을 돌아야 하는지다(세션·시작 요청이 있을 때 — 백그라운드 갱신이 참을
    // 돌려 유휴 대기를 짧게 한다, 35.13절 9). 그리는 것이 없어도 RunFrame이 실제 시간으로 돈다.
    bool NeedsFrames() const noexcept {
        return session_ || playRequests_.IsRequested();
    }

    // ShellTryoutState다(36.3절 16 — 세션이나 시작 요청이 있음, NeedsFrames와 같다).
    bool IsTryoutInProgress() const noexcept override {
        return NeedsFrames();
    }

    // ShellTryoutHost다.
    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override;
    // 창 집합의 입력 단계나 프레임 갱신에서 부른다. 창의 그리기 목록을 만드는 동안 부르면 이미 쌓은
    // 게임 UI의 텍스처가 제출 전에 사라진다.
    bool EndSessionOf(uint64 extension) noexcept override;

    // 지금 세션이다(없으면 null — self-test).
    TryoutSession* Session() const noexcept {
        return session_.Get();
    }

    // Outliner와 Inspector가 보는 World다(54장 STD371 — 도는 동안 게임 World, 아니면 편집 World).
    EditorWorldView& PanelWorld() noexcept {
        return panelWorld_;
    }

    // 지금 세션의 Tryout 설정 문맥이다(세션이 없거나 boot 함수가 없으면 null — self-test가 Tryout
    // Engine 문맥과 비교한다).
    config::ConfigContext* TryoutSettings() const noexcept;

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

    // EditDocumentGate다(ShellTryoutWorld.cpp): 게임 World를 고치는 명령이 도는 동안 세션에
    // 들어간다. 오류: 게임 프레임이나 다른 세션 호출 안 Busy, 도는 세션이 없음 NotReady.
    Result<void> Enter() noexcept override;
    void Leave() noexcept override;
    // 에디터 패널이 지금 게임 World를 따라가게 한다. 게임 프레임 밖에서 부른다.
    void FollowWorld() noexcept;
    // 청한 놓기나 잡기를 한다. 게임 프레임과 FollowWorld 뒤, 세션 밖에서 부른다.
    void TogglePossession() noexcept;
    // Simulate로 시작한 세션의 화면을 놓는다. 게임 World를 따라간 뒤, 세션 밖에서 부른다. 놓을
    // 자리가 없으면 Warning 뒤 플레이어를 바로 들인다.
    void StartEjected() noexcept;
    // 폰 없이 구경하던 플레이어를 놓은 화면이 보는 자리에 들인다(아니면 무동작). 세션 밖에서
    // 부른다.
    void StartSpectator() noexcept;
    // 게임 World의 선택을 비우고, 놓았으면 편집 World에서 고른 Actor의 짝을 고른다.
    void SelectForPossession() noexcept;
    Result<void> CollectCounterparts(World& game, Array<ObjectHandle>& out) noexcept;

    // Tick 본문이다(재진입 마커 안).
    void TickSession() noexcept;
    // 세션이 없는 셸 프레임의 PendingWork 결과 적용이다(35.6절 — Engine이 없으면 셸 몫).
    void ApplyPendingWork() noexcept;
    // 시작 요청을 처리한다(35.13절 3). 실패는 원인 로그 뒤 알림 하나다.
    void StartSession() noexcept;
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
    // 세션을 그 자리에서 끝내고 놓는다(셸 프레임 경계 — RunFrame 밖이다). 도는 동안 inSession_이다.
    void FinishSession() noexcept;
    // 세션 Engine의 EngineSubsystem 목록을 채운다(셸의 것 뒤에 Tryout 확장).
    Result<void> CollectSubsystems(const ShellTryoutSparks& sparks) noexcept;
    // 새 게임 창의 제목이다(UE GeneratePIEViewportWindowTitle).
    Text MakeWindowTitle() const noexcept;
    // 게임 화면을 닫는다(Engine을 끝내기 전 — 없으면 무동작).
    void CloseScreen() noexcept;
    // 새 게임 창을 닫고 마지막 크기와 자리를 기억한다(열리지 않았으면 무동작).
    void CloseGameWindow() noexcept;
    // 세션·게임 시작 설명·Tryout 설정 문맥을 이 순서로 놓는다(Engine이 문맥을 빌린다).
    void ReleaseSession() noexcept;
    // pause를 바꾼다(Pause·Resume 공용).
    void SetPaused(bool paused) noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    ShellLevels& levels_;
    EditorNotifications& notifications_;
    TextService* preview_ = nullptr;
    const config::ConfigContext* settings_ = nullptr;
    const ProjectLayout& layout_;
    const ProjectPluginSet& plugins_;
    const ShellAssetSource* assetSource_ = nullptr;
    SharedPtr<ui::CommandList> commands_;
    WeakPtr<ui::Application*> app_;
    // 도는 게임의 World를 보이는 소스와, 그것과 편집 World 가운데 패널에 보일 것을 고르는 소스다.
    TryoutWorldSource worldSource_;
    EditorWorldView panelWorld_;
    // 명령이 세션에 들어간 동안의 게임 글 공급자와 설정 lane 묶음이다.
    UniquePtr<TextContextProviderScope> gateText_;
    UniquePtr<cvar::ContextLaneBinding> gateLane_;
    uint32 gateDepth_ = 0;
    // 세션의 Tryout 설정 문맥이다(STD218 — Engine이 빌리므로 session_보다 먼저 선언해 나중에
    // 부순다. Play마다 새로 세운다).
    ShellTryoutSettings tryoutSettings_;
    // Sparks 프로그램 재료다(f-D1).
    ShellTryoutScripts scripts_;
    // Sparks 저장 compile이다(없으면 null — b-D8).
    ShellSparksSave* sparksSave_ = nullptr;
    // Sparks 디버거 채널이다(없으면 null).
    ShellSparksDebug* sparksDebug_ = nullptr;
    // 저장 compile 반영·표시다(32.98절 — 세션 ScriptSession의 관찰자가 가리키므로 session_보다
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
    // Tryout Engine의 EngineSubsystem 목록이다(세션 동안 Engine이 가리킨다).
    Array<EngineSubsystemType> engineSubsystems_;
    // 세션에 넣은 Tryout 확장이다(코드 lease를 쥐므로 session_보다 먼저 선언해 나중에 부순다).
    ShellTryoutExtensions sessionExtensions_;
    // 세션의 게임 시작 설명이다(35.15절 — GameInstanceClient가 그 문자열을 가리키므로 session_보다
    // 먼저 선언해 나중에 부순다. 시작마다 세션이 없을 때 새로 만든다).
    UniquePtr<GameStartConfig> start_;
    ShellTryoutPreferences preferences_;
    // 새 창에서 Play할 때의 창이다(게임 화면이 이 자리를 가리키므로 screen_보다 먼저 선언해 나중에
    // 부순다).
    TryoutGameWindow gameWindow_;
    String projectName_;
    String backendName_;
    // 세션의 게임 화면이다(Engine이 hook을 가리키므로 session_보다 먼저 선언해 나중에 부순다).
    UniquePtr<TryoutGameScreen> screen_;
    TryoutGameScreenArgs screenArgs_{};
    const ShellSceneConnection* sceneConnection_ = nullptr;
    ui::UiWindowSet* windows_ = nullptr;
    // 게임 UI에 반영한 글리프 그림의 판이다.
    uint64 fontContentSeen_ = 0;
    UniquePtr<TryoutSession> session_;
    double fixedFrameDeltaSeconds_ = 0.0;
    uint32 nextSessionId_ = 1;
    // Play 요청·저장 compile 대기·재시작이다(c-D4·c-D5).
    ShellTryoutPlayRequests playRequests_;
    bool engineGroupHeld_ = false;
    bool listening_ = false;
    bool ticking_ = false;
    // Tick 밖에서 세션에 닿는 중이다(RunInSession, FinishSession, Enter). 그 안에서 다시 닿거나
    // 끝내지 않는다.
    bool inSession_ = false;
    // 다음 Tick 끝에 조종을 놓거나 잡는다.
    bool possessEjectRequested_ = false;
    // 마지막으로 받은 시작 요청이 Simulate다(재시작도 따른다).
    bool simulate_ = false;
    // 이번 Tick 끝에 처음부터 놓은 화면으로 바꾼다.
    bool ejectOnStart_ = false;
    bool reentryReported_ = false;
    bool pendingWorkFailing_ = false;
};

} // namespace rocks::editor
