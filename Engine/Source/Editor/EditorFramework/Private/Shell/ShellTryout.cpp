#include "ShellTryout.h"

#include "ShellLevels.h"
#include "ShellSparksDebug.h"
#include "ShellSparksSave.h"
#include "ShellPreviewText.h"
#include "../Rendering/ShellSceneConnection.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Engine/PendingWorkRegistry.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PlatformWindow/Window.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// Tryout 시작 실패 알림 글이다(35.13절 3).
constexpr TextLiteral TryoutStartFailedText =
    Loc("Shell.Tryout.StartFailed", "Tryout could not start");
// 시작 실패 알림이 남는 시간(초)이다(사용자 파일 실패 알림과 같다).
constexpr float TryoutStartFailedExpire = 6.0f;
// Sparks 재시작 알림의 단추다(ScriptRuntime 35장 32.98절 c-D4).
constexpr TextLiteral TryoutRestartButtonText = Loc("Shell.Tryout.RestartButton", "Restart Tryout");
// Play가 Sparks 저장 compile을 기다리는 알림이다(32.101절 S1 — Stop이 기다림을 끝낸다).
constexpr TextLiteral TryoutWaitingForSparksText =
    Loc("Shell.Tryout.WaitingForSparks", "Waiting for the Sparks compile before Play...");

// 새 게임 창의 제목이다(UE "{GameName} Preview [NetMode: {NetMode}] {FixedFPS}
// ({PlatformBits}-bit/{RHIName})"). 프로젝트 없이 연 에디터는 이름을 뺀다.
constexpr TextLiteral TryoutWindowTitleText = Loc(
    "Shell.Tryout.WindowTitle", "{Project} Preview [NetMode: {NetMode}] ({Bits}-bit/{Backend})");
constexpr TextLiteral TryoutUnnamedWindowTitleText =
    Loc("Shell.Tryout.UnnamedWindowTitle", "Preview [NetMode: {NetMode}] ({Bits}-bit/{Backend})");
constexpr TextLiteral TryoutStandaloneText = Loc("Shell.Tryout.NetModeStandalone", "Standalone");
// 플레이어가 여럿일 때다(UE "{NetMode} {PIEInstance}").
constexpr TextLiteral TryoutNumberedNetModeText =
    Loc("Shell.Tryout.NumberedNetMode", "{NetMode} {Number}");

// 툴바 Play의 아이콘이다. 마지막 방식이 새 창이면 창 그림이다(UE RepeatLastPlay의 아이콘).
constexpr ui::VectorImageKey PlayNewWindowIcon =
    ui::VectorImageKey::FromPath("Toolbar/PlayNewWindow");

// 조종 놓기와 잡기다(54.5절 — UE GetPossessEjectLabel·GetPossessEjectTooltip).
constexpr TextLiteral TryoutEjectText = Loc("Shell.Tryout.Eject", "Eject");
constexpr TextLiteral TryoutEjectToolTip =
    Loc("Shell.Tryout.EjectToolTip",
        "Detaches from the player controller, allowing regular editor controls");
constexpr TextLiteral TryoutPossessText = Loc("Shell.Tryout.Possess", "Possess");
constexpr TextLiteral TryoutPossessToolTip =
    Loc("Shell.Tryout.PossessToolTip",
        "Attaches to the player controller, allowing normal gameplay controls");
constexpr ui::VectorImageKey EjectIcon = ui::VectorImageKey::FromPath("Toolbar/Eject");
constexpr ui::VectorImageKey PossessIcon = ui::VectorImageKey::FromPath("Toolbar/Possess");
constexpr ui::VectorImageKey SimulateIcon = ui::VectorImageKey::FromPath("Toolbar/Simulate");

} // namespace

ShellTryout::ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                         EditorNotifications& notifications, const config::ConfigContext* settings,
                         const ProjectLayout& layout, const ProjectPluginSet& plugins,
                         const ShellAssetSource* assetSource, ShellTryoutSettingsBoot settingsBoot,
                         ShellExtensions& extensions, ShellTryoutScripts scripts,
                         TextService* preview) noexcept
    : allocator_(allocator), modules_(modules), levels_(levels), notifications_(notifications),
      preview_(preview), settings_(settings),
      sparksReload_(allocator, &ShellTryout::NotifySparksReload, this), preferences_(settings),
      projectName_(allocator), backendName_(allocator),
      players_(allocator, {.modules = modules,
                           .level = levels.Session(),
                           .names = levels.Names(),
                           .tags = levels.Tags(),
                           .layout = layout,
                           .plugins = plugins,
                           .extensions = extensions,
                           .activity = activity_,
                           .settings = settings,
                           .assetSource = assetSource,
                           .settingsBoot = settingsBoot,
                           .scripts = scripts,
                           .preview = preview}),
      panelWorld_(allocator, levels.Session(), players_.Primary().WorldSource()),
      changed_(allocator) {
    // 레벨 재료의 New Level·Open Level 켜짐이 Tryout 상태를 본다(38장 세부 4).
    levels_.SetTryout(this);
    ShellTryoutPreferences* const preferences = &preferences_;
    players_.Primary().SetWindowClosed(Delegate<void(const TryoutWindowPlacement&)>::CreateLambda(
        [preferences](const TryoutWindowPlacement& last) noexcept {
            preferences->StoreWindow(last);
        }));
}

ShellTryout::~ShellTryout() noexcept {
    levels_.SetTryout(nullptr);
    SetSparksDebug(nullptr);
    if (listening_) {
        levels_.Session().RemoveListener(*this);
    }

    (void)SetWindows(nullptr);
    if (auto app = app_.Lock(); app && *app && commands_) {
        (*app)->RemoveWindowCommands(*commands_);
    }

    // 셸 종료는 세션을 그 자리에서 끝낸다(35.13절 4 — 셸 프레임 밖, RunFrame 밖이다).
    if (HasSession()) {
        players_.Finish();
        ForgetSession();
    }

    if (engineGroupHeld_) {
        modules_.ShutdownEngineGroup();
    }
}

bool ShellTryout::EndSessionOf(uint64 extension) noexcept {
    if (!HasSession() || !players_.UsesExtension(extension)) {
        return true;
    }

    players_.RequestStop();
    // Tick(RunFrame, 시작, 끝)이나 세션 호출 안에서는 Engine을 부술 수 없다. 다음 Tick이 끝낸다.
    if (activity_.IsBusy()) {
        return false;
    }

    players_.Finish();
    ForgetSession();
    if (playRequests_.TakeRestart()) {
        RequestPlay(simulate_);
    }

    return true;
}

Result<void> ShellTryout::Initialize(const ui::CommandSet& playWorld,
                                     const ui::BindingManager& bindings) noexcept {
    if (commands_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, playWorld, bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 보임·켜짐은 UE DebuggerCommands.cpp MapAction(392–513행)과 같다(35.14절 4).
    ShellTryout* self = this;
    // 스크립트가 멈춰 있으면(DB-D18) Resume과 Stop만 남는다.
    const auto running = [self]() noexcept { return self->CanStop() && !self->IsScriptStopped(); };
    const auto paused = [self]() noexcept { return self->IsPaused() && !self->IsScriptStopped(); };
    const auto playing = [self]() noexcept {
        return self->CanStop() && !self->IsPaused() && !self->IsScriptStopped();
    };
    const auto resumable = [self]() noexcept {
        return self->IsPaused() || self->IsScriptStopped();
    };
    auto mapped = list.Value()->Map(
        PlayWorldPlayCommand,
        // 조종을 놓은 화면에서는 다시 잡는다(UE PlayInViewport_Clicked의 ToggleBetweenPIEandSIE).
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
             if (self->CanPossess()) {
                 self->RequestPossessEject();
             } else {
                 self->RequestPlay();
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda(
             [self]() noexcept { return self->CanPlay() || self->CanPossess(); }),
         .isVisible =
             Delegate<bool()>::CreateLambda([self]() noexcept { return !self->HasSession(); }),
         .describe = Delegate<Text()>::CreateLambda([self]() noexcept {
             // 마지막 방식의 명령 설명이다(UE GetRepeatLastPlayToolTip).
             const ui::CommandInfo* last = self->commands_->Definitions().Find(
                 self->PlayMode() == TryoutPlayMode::NewWindow ? PlayWorldPlayInNewWindowCommand
                                                               : PlayWorldPlayInViewportCommand);
             return last != nullptr ? last->description.Clone() : Text();
         }),
         .icon = Delegate<ui::VectorImageKey()>::CreateLambda([self]() noexcept {
             return self->PlayMode() == TryoutPlayMode::NewWindow ? PlayNewWindowIcon
                                                                  : ui::icons::Play;
         })});
    // 돌고 있을 때도 켜진다. 누르면 방식을 바꾸고 세션을 끝낸다(UE PlayInViewport_CanExecute).
    const auto mapMode = [self, &list](Guid command, TryoutPlayMode mode) noexcept {
        return list.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda(
                          [self, mode]() noexcept { self->PlayIn(mode); }),
                      .canExecute = Delegate<bool()>::CreateLambda(
                          [self]() noexcept { return self->CanPlay() || self->NeedsFrames(); }),
                      .isChecked = Delegate<bool()>::CreateLambda(
                          [self, mode]() noexcept { return self->PlayMode() == mode; })});
    };
    if (mapped) {
        mapped = mapMode(PlayWorldPlayInViewportCommand, TryoutPlayMode::SelectedViewport);
    }

    if (mapped) {
        mapped = mapMode(PlayWorldPlayInNewWindowCommand, TryoutPlayMode::NewWindow);
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldStopCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RequestStop(); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self]() noexcept { return self->CanStopOrCancelWait(); })});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldTogglePauseCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->TogglePause(); }),
             .canExecute = Delegate<bool()>::CreateLambda(running),
             .isVisible = Delegate<bool()>::CreateLambda(running)});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldPauseCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Pause(); }),
             .canExecute = Delegate<bool()>::CreateLambda(playing),
             .isVisible = Delegate<bool()>::CreateLambda(playing)});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldResumeCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Resume(); }),
             .canExecute = Delegate<bool()>::CreateLambda(resumable),
             .isVisible = Delegate<bool()>::CreateLambda(resumable),
             .icon = Delegate<ui::VectorImageKey()>::CreateLambda([self]() noexcept {
                 return self->IsEjected() ? SimulateIcon : ui::icons::Play;
             })});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldSkipCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Skip(); }),
             .canExecute = Delegate<bool()>::CreateLambda(paused)});
    }

    if (mapped) {
        mapped = list.Value()->Map(PlayWorldMouseControlCommand,
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { self->players_.ReleaseInput(); }),
                                    .canExecute = Delegate<bool()>::CreateLambda(running)});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldSimulateCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Simulate(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanSimulate(); }),
             .isVisible = Delegate<bool()>::CreateLambda(
                 [self]() noexcept { return !self->HasSession(); })});
    }

    if (mapped) {
        // 이름과 그림은 할 일을 따른다(UE GetPossessEjectLabel·GetPossessEjectImage).
        const auto possessable = [self]() noexcept { return self->CanPossessEject(); };
        mapped = list.Value()->Map(
            PlayWorldPossessEjectCommand,
            {.execute =
                 Delegate<void()>::CreateLambda([self]() noexcept { self->RequestPossessEject(); }),
             .canExecute = Delegate<bool()>::CreateLambda(possessable),
             .isVisible = Delegate<bool()>::CreateLambda(possessable),
             .describe = Delegate<Text()>::CreateLambda([self]() noexcept {
                 return Text(self->IsEjected() ? TryoutPossessToolTip : TryoutEjectToolTip);
             }),
             .label = Delegate<Text()>::CreateLambda([self]() noexcept {
                 return Text(self->IsEjected() ? TryoutPossessText : TryoutEjectText);
             }),
             .icon = Delegate<ui::VectorImageKey()>::CreateLambda(
                 [self]() noexcept { return self->IsEjected() ? PossessIcon : EjectIcon; })});
    }

    if (mapped) {
        mapped = panelWorld_.Initialize();
    }

    if (mapped) {
        mapped = levels_.Session().AddListener(*this);
    }

    if (!mapped) {
        return mapped;
    }

    listening_ = true;
    commands_ = Move(list.Value());
    return Result<void>::Success();
}

Result<void> ShellTryout::AttachCommands(ui::Application& app,
                                         const SharedPtr<ui::Element>& scope) noexcept {
    if (!commands_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (app_.Lock()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<void>::Failure(weak.Error());
    }

    if (auto added = app.AddWindowCommands(commands_, scope); !added) {
        return added;
    }

    app_ = Move(weak.Value());
    return Result<void>::Success();
}

bool ShellTryout::CanPlay() const noexcept {
    return levels_.Session().IsOpen() && !HasSession() && !playRequests_.IsRequested();
}

void ShellTryout::Pause() noexcept {
    SetPaused(true);
}

void ShellTryout::Resume() noexcept {
    // 멈춘 스크립트를 먼저 이어 간다. pause는 그대로다(pause 중 Skip한 프레임에서 멈췄을 수 있다).
    if (IsScriptStopped()) {
        sparksDebug_->Continue();
        return;
    }

    SetPaused(false);
}

bool ShellTryout::IsScriptStopped() const noexcept {
    return sparksDebug_ != nullptr && sparksDebug_->IsStopped();
}

void ShellTryout::SetSparksDebug(ShellSparksDebug* debug) noexcept {
    if (sparksDebug_ != nullptr) {
        sparksDebug_->SetStopAction({});
        sparksDebug_->SetStopChanged({});
    }

    sparksDebug_ = debug;
    if (sparksDebug_ != nullptr) {
        ShellTryout* const self = this;
        sparksDebug_->SetStopAction(
            Delegate<void()>::CreateLambda([self]() noexcept { self->RequestStop(); }));
        sparksDebug_->SetStopChanged(
            Delegate<void(bool)>::CreateLambda([self](bool stopped) noexcept {
                // 멈춘 게임이 마우스를 쥐고 있으면 Resume 단추를 누를 수 없다. 셸 프레임이 멈추므로
                // 다른 게임도 함께 멈춘다.
                self->players_.SetSuspended(stopped);
            }));
    }
}

void ShellTryout::TogglePause() noexcept {
    SetPaused(!IsPaused());
}

void ShellTryout::SetPaused(bool paused) noexcept {
    if (!CanStop() || IsPaused() == paused) {
        Log::Info(LogEditorFramework, "{Action} is ignored: the Tryout session is {State}",
                  paused ? StringView("Pause") : StringView("Resume"),
                  !CanStop() ? StringView("not running")
                             : (paused ? StringView("paused") : StringView("running")));
        return;
    }

    players_.SetPaused(paused);
}

void ShellTryout::Skip() noexcept {
    if (!IsPaused()) {
        Log::Info(LogEditorFramework, "Skip is ignored: the Tryout session is not paused");
        return;
    }

    players_.AdvanceFrame();
}

void ShellTryout::RequestPlay(bool simulate) noexcept {
    if (!CanPlay()) {
        StringView reason = "a Tryout session is already running";
        if (!levels_.Session().IsOpen()) {
            reason = "no level is open";
        } else if (playRequests_.IsRequested()) {
            reason = "Play is already requested";
        } else if (HasSession() && !CanStop()) {
            reason = "the previous Tryout session is still stopping";
        }

        Log::Info(LogEditorFramework, "Play is ignored: {Reason}", reason);
        return;
    }

    simulate_ = simulate;
    playRequests_.RequestPlay();
    // 이번 Step의 유휴 대기 상한은 입력 처리 전에 정해졌으므로 깨워 다음 셸 프레임을 바로 돈다.
    platform::WakeMessageWait();
}

bool ShellTryout::CanSimulate() const noexcept {
    return HasSession() ? CanPossessEject() && !IsEjected() : CanPlay();
}

void ShellTryout::Simulate() noexcept {
    if (!CanSimulate()) {
        return;
    }

    if (HasSession()) {
        RequestPossessEject();
        return;
    }

    // 다음 Play는 레벨 viewport에서 돈다(UE GetLastPlaySessionCommand의 PlayMode_Simulate).
    preferences_.SetPlayMode(TryoutPlayMode::SelectedViewport);
    RequestPlay(true);
}

void ShellTryout::PlayIn(TryoutPlayMode mode) noexcept {
    preferences_.SetPlayMode(mode);
    if (mode == TryoutPlayMode::SelectedViewport && CanPossess()) {
        RequestPossessEject();
    } else if (NeedsFrames()) {
        RequestStop();
    } else {
        RequestPlay();
    }
}

Result<void> ShellTryout::SetWindowNames(StringView project, StringView backend) noexcept {
    if (auto named = projectName_.TryAssign(project); !named) {
        return named;
    }

    return backendName_.TryAssign(backend);
}

Text ShellTryout::MakeWindowTitle(const Optional<int32>& number) const noexcept {
    const Text netMode = number ? TryoutNumberedNetModeText.Format(
                                      {{"NetMode", Text(TryoutStandaloneText)},
                                       {"Number", Text::Integer(static_cast<int64>(*number))}})
                                : Text(TryoutStandaloneText);
    const Text bits = Text::Integer(static_cast<int64>(sizeof(void*) * 8));
    const Text backend = Text::FromValue(backendName_.View());
    if (projectName_.IsEmpty()) {
        return TryoutUnnamedWindowTitleText.Format(
            {{"NetMode", netMode}, {"Bits", bits}, {"Backend", backend}});
    }

    return TryoutWindowTitleText.Format({{"Project", Text::FromValue(projectName_.View())},
                                         {"NetMode", netMode},
                                         {"Bits", bits},
                                         {"Backend", backend}});
}

void ShellTryout::SetSparksSave(ShellSparksSave* save) noexcept {
    sparksSave_ = save;
    // 단 뒤에 끝난 compile만 반영한다.
    seenSparksCompiles_ = save != nullptr ? save->CompileCount() : 0;
}

void ShellTryout::SetScreen(ShellSceneRendering* scenes, TryoutViewports* viewports) noexcept {
    screenArgs_.scenes = scenes;
    screenArgs_.viewports = viewports;
}

void ShellTryout::SetGameUi(const TryoutGameUiArgs& args,
                            const ShellSceneConnection* connection) noexcept {
    screenArgs_.ui = args;
    sceneConnection_ = connection;
}

Result<void> ShellTryout::SetWindows(ui::UiWindowSet* windows) noexcept {
    if (windows_ != nullptr) {
        // 창은 사라지며 만들던 글자를 확정한다. 게임의 처리기가 세션 밖에서 돌지 않게 먼저 뗀다.
        players_.ReleaseInput();
        players_.DetachWindows();
        windows_->RemoveListener(*this);
    }

    windows_ = windows;
    if (windows == nullptr) {
        return Result<void>::Success();
    }

    auto added = windows->AddListener(*this);
    if (!added) {
        windows_ = nullptr;
    }

    return added;
}

void ShellTryout::OnWindowArranged(ui::UiWindow& window, ui::UiDrawBuffer& buffer) noexcept {
    players_.DrawUi(window, buffer, windows_->FontContentRevision());
}

void ShellTryout::OnTexturesUploaded(uint64 beforeUpload) noexcept {
    players_.NoteTexturesUploaded(beforeUpload);
}

bool ShellTryout::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    TryoutPlayer* const player = players_.FindByWindow(window);
    return player != nullptr && player->Window().ShouldClose(window);
}

Result<void> ShellTryout::OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept {
    TryoutPlayer* const player = players_.FindByWindow(window);
    if (player == nullptr || !player->Window().IsOpen()) {
        return Result<void>::Success();
    }

    // 셸이 끝나며 남은 창을 닫는다. 세션은 이 객체의 소멸이 끝낸다.
    if (!closeRequested) {
        player->CloseWindow();
        return Result<void>::Success();
    }

    // 사용자가 어느 플레이어의 창이든 닫으면 모두 끝낸다. 창은 세션이 끝날 때 닫는다(UE
    // OnPIEWindowClosed).
    RequestStop();
    return Result<void>::Failure(ErrorCode::Busy);
}

void ShellTryout::OnWindowRemoved(ui::UiWindow& window) noexcept {
    if (TryoutPlayer* const player = players_.FindByWindow(window); player != nullptr) {
        player->Window().OnRemoved(window);
    }
}

void ShellTryout::RequestRestart() noexcept {
    CloseRestartNotice();
    if (!HasSession()) {
        RequestPlay(simulate_);
        return;
    }

    Log::Info(LogEditorFramework, "Tryout restarts to apply the Sparks changes");
    RequestStop();
    playRequests_.RequestRestartAfterStop();
}

void ShellTryout::RequestStop() noexcept {
    if (playRequests_.Cancel()) {
        Log::Info(LogEditorFramework, "Play no longer waits for the Sparks compile");
    }

    CloseWaitNotice();
    players_.RequestStop();
    // 멈춘 실행을 가운데서 버리지 않는다. 이어 간 뒤 다음 Tick이 세션을 끝낸다.
    if (IsScriptStopped()) {
        sparksDebug_->Abandon();
    }
}

void ShellTryout::OnLevelChanged(EditorLevelSession&) noexcept {
    // 레벨이 바뀌면 세션을 끝낸다(UE도 맵이 바뀌면 PIE를 끝낸다). Engine은 다음 Tick에 부순다 —
    // 편입한 사본은 편집 World를 가리키지 않는다(35.13절 4).
    if (playRequests_.IsRequested() || CanStop()) {
        Log::Info(LogEditorFramework, "The level changed; the Tryout session stops");
    }

    RequestStop();
}

void ShellTryout::Tick() noexcept {
    // STD180 (5): Tick은 셸 프레임 갱신에서만 한 번 돈다. Tryout RunFrame 안에서 셸 펌프가 다시
    // 프레임 갱신을 부르면(막는 작업의 진행 창 등) 들어가지 않는다.
    if (activity_.ticking) {
        // 중첩 구간마다 한 번만 알린다(중첩 루프가 프레임마다 다시 부를 수 있다).
        if (!reentryReported_) {
            Log::Error(LogEditorFramework,
                       "The Tryout tick was re-entered from a nested shell frame; nested ticks "
                       "are skipped");
            reentryReported_ = true;
        }

        return;
    }

    players_.LeaveEndingGames();
    activity_.ticking = true;
    TickSession();
    activity_.ticking = false;
    players_.FollowWorlds();
    if (ejectOnStart_) {
        ejectOnStart_ = false;
        players_.Primary().StartEjected();
    }

    if (possessEjectRequested_) {
        possessEjectRequested_ = false;
        // 이 프레임에 스크립트가 멈췄을 수 있다.
        if (CanPossessEject()) {
            players_.Primary().TogglePossession();
        }
    }

    reentryReported_ = false;
    if (const bool inProgress = IsTryoutInProgress(); inProgress != reportedInProgress_) {
        reportedInProgress_ = inProgress;
        changed_.Broadcast();
    }
}

void ShellTryout::TickSession() noexcept {
    // 저장 compile 결과 반영이다(32.98절 c-D2 — RunFrame 밖, Play 앞).
    ApplySparksCompile();
    TickPlayRequest();
    if (!HasSession()) {
        // 게임이 없는 프레임은 셸이 백그라운드 결과를 적용한다. Play가 기다리는 동안도 그렇다.
        ApplyPendingWork();
        return;
    }

    players_.Step();
    if (HasSession()) {
        // 적용 결과 알림이다(c-D3). 반영하자마자 거절한 게임과 이번 프레임 끝에 적용한 게임을 알림
        // 하나로 모은다(Docs/Design/RocksStrata 57.4절 9).
        sparksReload_.Flush();
        return;
    }

    ForgetSession();
    // 재시작은 세션을 놓은 다음 Tick에 Play다(c-D4).
    if (playRequests_.TakeRestart()) {
        RequestPlay(simulate_);
    }
}

void ShellTryout::ApplyPendingWork() noexcept {
    // 등록소는 엔진 묶음이 올린다 — 묶음이 내려가 있으면 적용할 일도 없다.
    PendingWorkRegistry* registry = modules_.Services().Find<PendingWorkRegistry>();
    if (registry == nullptr) {
        return;
    }

    PendingWorkPumpParams pump;
    pump.timeBudgetNanoseconds = PendingWorkFrameBudgetNanoseconds;
    auto applied = registry->ApplyCompleted(pump);
    // 연속 실패는 첫 번째만 알린다(Engine 프레임과 같은 규칙).
    if (!applied && !pendingWorkFailing_) {
        Log::Warning(LogEditorFramework, "Pending work results could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }

    pendingWorkFailing_ = !applied;
}

Result<void> ShellTryout::CopyLevel(TryoutLevelBody& body) noexcept {
    EditorLevelSession& level = levels_.Session();
    // 열린 transaction(끌기)을 취소한다(UE PlayLevel.cpp 2612행 — 복제가 끌기 중간 값을 갖지
    // 않게).
    if (WorldDocument* document = level.Document();
        document != nullptr && document->History().IsOpen()) {
        const uint64 open = document->History().OpenId();
        if (auto canceled = document->History().Cancel(open); !canceled) {
            Log::Warning(LogEditorFramework,
                         "Tryout could not cancel the open transaction {Id} ({Error}); copying the "
                         "current values",
                         open, ErrorCodeName(canceled.Error()));
        } else {
            Log::Info(LogEditorFramework, "Tryout canceled the open transaction {Id}", open);
        }
    }

    // 원인 Error는 실패한 쪽이 남긴다.
    World& edit = *level.GetWorld();
    if (auto synced = SyncLevelsForTryout(edit); !synced) {
        return synced;
    }

    if (auto encoded =
            EncodeLevelForTryout(allocator_, edit, level.Level(), body, &levels_.Hooks());
        !encoded) {
        return encoded;
    }

    return preferences_.Read().worldStreaming
               ? EncodeLevelStreamingForTryout(allocator_, edit, level.Level(), levels_.Hooks(),
                                               levels_.Packages(), body)
               : Result<void>::Success();
}

Result<void> ShellTryout::HoldEngineGroup() noexcept {
    // Stop마다 묶음 모듈이 내려가지 않게 셸이 하나 쥔다(STD175).
    if (engineGroupHeld_) {
        return Result<void>::Success();
    }

    const ModuleLoadReport started = modules_.StartEngineGroup();
    if (!started.IsOk()) {
        Log::Error(LogEditorFramework,
                   "Tryout engine modules could not start ({Code}): {Module} failed at "
                   "{Stage}: {Message}",
                   ModuleLoadCodeName(started.code), StringView(started.failed),
                   StringView(started.stage), StringView(started.message));
        return Result<void>::Failure(
            started.error != ErrorCode::None ? started.error : ErrorCode::DependencyFailed);
    }

    engineGroupHeld_ = true;
    return Result<void>::Success();
}

void ShellTryout::StartSession() noexcept {
    if (!levels_.Session().IsOpen() || levels_.Session().GetWorld() == nullptr) {
        Log::Info(LogEditorFramework, "Play is ignored: the level closed before Tryout started");
        return;
    }

    onStarting_.ExecuteIfBound();
    // 게임 화면은 레벨 탭에 있다(43.4.4절 5).
    levels_.RevealLevel();

    TryoutLevelBody body(allocator_);
    Result<void> ready = CopyLevel(body);
    if (ready) {
        ready = HoldEngineGroup();
    }

    // 게임 미리보기 언어를 고른다(Localization 8.4절 LZ3f3 — 시작 때 한 번, UE PIE 시작과 같다).
    // 쓸 수 없는 값은 Warning 뒤 원문이고, 원문도 고르지 못하면(할당 실패) Error를 남기고 시작하지
    // 않는다.
    if (ready && preview_ != nullptr) {
        ready = ApplyPreviewCulture(
            *preview_, settings_ != nullptr ? ReadPreviewCultureSetting(*settings_) : StringView());
    }

    if (!ready) {
        NotifyStartFailed(ready.Error());
        return;
    }

    String mapName(allocator_);
    if (auto named = levels_.LevelName(mapName); !named) {
        Log::Warning(LogEditorFramework,
                     "The Tryout map name could not be made ({Error}); using the default name",
                     ErrorCodeName(named.Error()));
        mapName.Clear();
    }

    const TryoutPlaySettings play = preferences_.Read();
    const bool newWindow = !simulate_ && play.lastPlayMode == TryoutPlayMode::NewWindow;
    TryoutPlayersStart start;
    start.first = TryoutPlayerStart{
        .mapName = mapName.View(),
        .play = play,
        .packages = &levels_.Packages(),
        .simulate = simulate_,
        .fixedFrameDeltaSeconds = fixedFrameDeltaSeconds_,
        .newWindow = newWindow ? windows_ : nullptr,
        .commands = commands_,
        .screen = screenArgs_,
        // 저장 감시가 지금 소스 상태를 알면 훑지 않는다(ScriptRuntime 32.97절 b-D8).
        .knownSources = sparksSave_ != nullptr && sparksSave_->KnowsSources()
                            ? &sparksSave_->LastScan()
                            : nullptr,
        .notifySparks = &ShellTryout::NotifySparks,
        .notifyState = this};
    start.first.screen.ui.assets =
        sceneConnection_ != nullptr ? sceneConnection_->UiAssets() : nullptr;
    start.first.screen.ui.connection =
        sceneConnection_ != nullptr && sceneConnection_->IsRunning() ? sceneConnection_ : nullptr;

    start.windows = windows_;
    // 구경하며 시작하면 주 플레이어 하나만 돈다(STD386).
    start.count = simulate_ ? 1 : play.numberOfPlayers;
    const bool several = start.count > 1;
    start.title = Delegate<Text(int32)>::CreateLambda([this, several](int32 index) noexcept {
        return MakeWindowTitle(several ? Optional<int32>(index) : Optional<int32>());
    });
    const Result<void> started = players_.Start(Move(start), Move(body));
    ShowPlayersInPanels();
    if (!started) {
        NotifyStartFailed(started.Error());
        if (!HasSession()) {
            ForgetSession();
        }

        return;
    }

    // 새 세션은 새 목록을 읽었다. 앞 세션의 재시작 알림을 닫고(32.101절 S2) 적용 결과 관찰자를
    // 건다(32.98절 c-D3).
    CloseRestartNotice();
    for (int32 index = 0; index < players_.Count(); ++index) {
        TryoutPlayer& player = players_.At(index);
        player.RunWithSettings([this, index, &player]() noexcept {
            sparksReload_.OnSessionStarted(index, *player.Session(), player.RunsScripts());
        });
    }

    ejectOnStart_ = simulate_;
}

void ShellTryout::ShowPlayersInPanels() noexcept {
    panelWorld_.SetPlayerCount(static_cast<usize>(players_.Count()));
    // 플레이어 객체는 한 번 만들면 남으므로 이미 더한 것은 건너뛴다.
    for (int32 index = static_cast<int32>(panelWorld_.TryoutCount()); index < players_.Count();
         ++index) {
        if (auto added = panelWorld_.AddTryout(players_.At(index).WorldSource()); !added) {
            Log::Warning(LogEditorFramework,
                         "The world of Tryout player {Index} is not shown in the panels ({Error})",
                         index, ErrorCodeName(added.Error()));
            return;
        }
    }
}

void ShellTryout::ApplySparksCompile() noexcept {
    if (sparksSave_ == nullptr || sparksSave_->CompileCount() == seenSparksCompiles_) {
        return;
    }

    seenSparksCompiles_ = sparksSave_->CompileCount();
    const ProjectRebuildState result = sparksSave_->LastResult();
    if (!sparksReload_.OnCompileFinished(result)) {
        return;
    }

    // ReloadProgram은 Tryout Engine 호출이다(lane 안 — STD218, RunFrame 밖 — STD180).
    for (int32 index = 0; index < players_.Count(); ++index) {
        TryoutPlayer& player = players_.At(index);
        if (player.HasSession()) {
            player.RunWithSettings([this, index, &player]() noexcept {
                sparksReload_.ReloadGame(index, *player.Session());
            });
        }
    }
}

void ShellTryout::TickPlayRequest() noexcept {
    if (!playRequests_.IsRequested()) {
        return;
    }

    bool dirty = sparksSave_ != nullptr && sparksSave_->IsDirty();
    if (dirty) {
        // 조용한 시간을 기다리지 않고 지금 판정한다(c-D5 — 붙잡혔거나 compile 중이면 할 일 없음).
        sparksSave_->CompileNow();
        dirty = sparksSave_->IsDirty();
    }

    switch (playRequests_.Next(dirty)) {
    case TryoutPlayStep::Start:
        CloseWaitNotice();
        StartSession();
        return;
    case TryoutPlayStep::WaitBegan: {
        Log::Info(LogEditorFramework, "Play waits for the Sparks compile");
        ui::NotificationInfo info(allocator_);
        info.text = Text(TryoutWaitingForSparksText);
        info.fireAndForget = false;
        // 띄우지 못하면 Add가 원인 Warning을 남긴다(기다림은 Stop으로 끝낼 수 있다).
        auto added = notifications_.Add(Move(info));
        if (added) {
            added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
            waitNotice_ = added.Value();
        }

        return;
    }
    case TryoutPlayStep::Waiting:
    case TryoutPlayStep::None:
        return;
    }
}

void ShellTryout::CloseWaitNotice() noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = waitNotice_.Lock(); notice) {
        notice->ExpireAndFadeout();
    }

    waitNotice_.Reset();
}

void ShellTryout::CloseRestartNotice() noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = restartNotice_.Lock(); notice) {
        notice->ExpireAndFadeout();
    }

    restartNotice_.Reset();
}

void ShellTryout::ForgetSession() noexcept {
    // 같은 Step에서 끝난 세션의 적용 결과도 알린다(32.101절 N1 — 재시작 알림은 띄우지 않는다).
    // 열린 재시작 알림은 끝난 세션의 것이다(S2).
    sparksReload_.OnSessionEnded();
    CloseRestartNotice();
    possessEjectRequested_ = false;
    ejectOnStart_ = false;
}

bool ShellTryout::CanPossessEject() const noexcept {
    return !IsScriptStopped() && players_.Primary().CanPossessEject();
}

void ShellTryout::RequestPossessEject() noexcept {
    if (CanPossessEject()) {
        possessEjectRequested_ = true;
        platform::WakeMessageWait();
    }
}

void ShellTryout::NotifySparks(const TextLiteral& text, StringView detail, void* state) noexcept {
    ShellTryout& self = *static_cast<ShellTryout*>(state);
    ui::NotificationInfo info(self.allocator_);
    info.text = Text(text);
    info.subText = Text::FromValue(detail);
    info.expireDuration = TryoutStartFailedExpire;
    (void)self.notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)self.notifications_.Add(Move(info));
}

void ShellTryout::NotifySparksReload(const SparksReloadNotice& notice, void* state) noexcept {
    ShellTryout& self = *static_cast<ShellTryout*>(state);
    // 재시작 알림은 하나만 둔다(이미 열렸으면 그대로).
    if (notice.restart && self.restartNotice_.Lock()) {
        return;
    }

    ui::NotificationInfo info(self.allocator_);
    info.text = Text(*notice.text);
    info.subText = Text::FromValue(notice.detail);
    info.expireDuration = TryoutStartFailedExpire;
    if (notice.failure) {
        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)self.notifications_.AddShowLogLink(info);
    } else if (!notice.restart) {
        info.defaultState = ui::NotificationCompletionState::Success;
    }

    if (notice.restart) {
        // 사람이 고를 때까지 남는다(c-D4).
        info.fireAndForget = false;
        info.useThrobber = false;
        info.useSuccessFailIcons = false;
        ShellTryout* owner = &self;
        if (!info.buttons.TryPushBack(
                ui::NotificationButtonInfo{.text = Text(TryoutRestartButtonText),
                                           .onClicked = Delegate<void()>::CreateLambda(
                                               [owner]() noexcept { owner->RequestRestart(); })})) {
            Log::Warning(LogEditorFramework,
                         "The Sparks restart notification could not be built ({Error})",
                         ErrorCodeName(ErrorCode::OutOfMemory));
            return;
        }
    }

    // 같은 일의 실패 알림은 하나만 둔다(32.101절 N3 — 새 실패가 앞 알림을 바꾼다).
    if (notice.failure) {
        if (const SharedPtr<ui::NotificationItem> previous = self.failureNotice_.Lock(); previous) {
            previous->Fadeout();
        }

        self.failureNotice_.Reset();
    }

    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    auto added = self.notifications_.Add(Move(info));
    if (!added) {
        return;
    }

    if (notice.restart) {
        added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
        self.restartNotice_ = added.Value();
    } else if (notice.failure) {
        self.failureNotice_ = added.Value();
    }
}

void ShellTryout::NotifyStartFailed(ErrorCode error) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text(TryoutStartFailedText);
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = TryoutStartFailedExpire;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_.Add(Move(info));
}

} // namespace rocks::editor
