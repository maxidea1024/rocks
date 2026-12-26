#include "ShellTryout.h"

#include "ShellAssetSource.h"
#include "ShellLevels.h"
#include "ShellSparksDebug.h"
#include "ShellSparksSave.h"
#include "ShellPreviewText.h"
#include "../Rendering/ShellSceneConnection.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Engine/PendingWorkRegistry.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PlatformWindow/Window.h>
#include <Projects/ProjectPluginSet.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>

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

// Simulate로 시작한 맵의 options다. 플레이어가 폰 없이 구경만 한다(MapDesc::options).
constexpr StringView SimulateMapOptions = "?SpectatorOnly=1";

} // namespace

ShellTryout::ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                         EditorNotifications& notifications, const config::ConfigContext* settings,
                         const ProjectLayout& layout, const ProjectPluginSet& plugins,
                         const ShellAssetSource* assetSource, ShellTryoutSettingsBoot settingsBoot,
                         ShellExtensions& extensions, ShellTryoutScripts scripts,
                         TextService* preview) noexcept
    : allocator_(allocator), modules_(modules), levels_(levels), notifications_(notifications),
      preview_(preview), settings_(settings), layout_(layout), plugins_(plugins),
      assetSource_(assetSource), worldSource_(allocator, *this, &levels.Session()),
      panelWorld_(allocator, levels.Session(), worldSource_),
      tryoutSettings_(allocator, settings, settingsBoot), scripts_(scripts),
      sparksReload_(allocator, &ShellTryout::NotifySparksReload, this),
      engineSubsystems_(allocator), sessionExtensions_(allocator, extensions),
      preferences_(settings), gameWindow_(allocator), projectName_(allocator),
      backendName_(allocator) {
    // 레벨 재료의 New Level·Open Level 켜짐이 Tryout 상태를 본다(38장 세부 4).
    levels_.SetTryout(this);
    screenArgs_.worlds = &worldSource_;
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
    if (session_) {
        FinishSession();
    }

    if (engineGroupHeld_) {
        modules_.ShutdownEngineGroup();
    }
}

void ShellTryout::FinishSession() noexcept {
    // 게임 코드(EndPlay)는 미리보기 언어로 돈다(Localization 8.4절 LZ3f3).
    const TextContextProviderScope previewText(TryoutTextProvider(preview_));
    if (screen_) {
        screen_->LeaveEjected();
    }

    session_->RequestStop();

    // 끝나지 않으면(Stopping) 세션 소멸자가 Warning과 함께 Shutdown한다 — 여기서 다시 남기지
    // 않는다. Engine 호출은 Tryout 설정 묶음 안이다(STD218).
    inSession_ = true;
    tryoutSettings_.Run([this]() noexcept {
        if (Engine* engine = session_->GetEngine(); engine != nullptr) {
            sessionExtensions_.NotifyEnding(*engine);
        }

        CloseScreen();
        (void)session_->Step();
        session_.Reset();
    });
    inSession_ = false;
    ReleaseSession();
    FollowWorld();
}

bool ShellTryout::EndSessionOf(uint64 extension) noexcept {
    if (!session_ || !sessionExtensions_.Contains(extension)) {
        return true;
    }

    session_->RequestStop();
    // Tick(RunFrame, 시작, 끝)이나 세션 호출 안에서는 Engine을 부술 수 없다. 다음 Tick이 끝낸다.
    if (ticking_ || inSession_) {
        return false;
    }

    FinishSession();
    if (playRequests_.TakeRestart()) {
        RequestPlay(simulate_);
    }

    return true;
}

Result<void> ShellTryout::RunInSession(const Delegate<void(Engine&)>& run) noexcept {
    if (ticking_ || inSession_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Engine* engine = CanStop() && !session_->WillStop() ? session_->GetEngine() : nullptr;
    if (engine == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    inSession_ = true;
    // 게임 코드는 Tick과 같이 미리보기 언어로 푼다.
    const TextContextProviderScope previewText(TryoutTextProvider(preview_));
    tryoutSettings_.Run([&run, engine]() noexcept { run.Execute(*engine); });
    inSession_ = false;
    return Result<void>::Success();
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
                                   {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                        if (self->screen_) {
                                            self->screen_->Input().ReleaseToEditor();
                                        }
                                    }),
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

Result<void> ShellTryout::AttachCommands(ui::Application& app) noexcept {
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

    if (auto added = app.AddWindowCommands(commands_); !added) {
        return added;
    }

    app_ = Move(weak.Value());
    return Result<void>::Success();
}

bool ShellTryout::CanPlay() const noexcept {
    return levels_.Session().IsOpen() && !session_ && !playRequests_.IsRequested();
}

bool ShellTryout::CanStop() const noexcept {
    return session_ && session_->State() == TryoutState::Running;
}

bool ShellTryout::IsPaused() const noexcept {
    return CanStop() && session_->IsPaused();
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
                // 멈춘 게임이 마우스를 쥐고 있으면 Resume 단추를 누를 수 없다.
                if (self->screen_) {
                    self->screen_->Input().SetSuspended(stopped);
                }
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

    if (auto changed = session_->SetPaused(paused); !changed) {
        Log::Warning(LogEditorFramework, "Tryout session {Id} could not {Action} ({Error})",
                     session_->Id(), paused ? StringView("pause") : StringView("resume"),
                     ErrorCodeName(changed.Error()));
        return;
    }

    Log::Info(LogEditorFramework, "Tryout session {Id} {State}", session_->Id(),
              paused ? StringView("paused") : StringView("resumed"));
    if (!screen_) {
        return;
    }

    // 멈춘 동안은 에디터를 쓴다. 이어 하면 키보드를 게임에 준다(UE TogglePlayPause_Clicked).
    if (paused) {
        screen_->Input().ReleaseToEditor();
    } else {
        screen_->Input().FocusGame();
    }
}

void ShellTryout::Skip() noexcept {
    if (!IsPaused()) {
        Log::Info(LogEditorFramework, "Skip is ignored: the Tryout session is not paused");
        return;
    }

    if (auto requested = session_->RequestSingleStep(); !requested) {
        Log::Warning(LogEditorFramework,
                     "Tryout session {Id} could not advance a single frame ({Error})",
                     session_->Id(), ErrorCodeName(requested.Error()));
    }
}

void ShellTryout::RequestPlay(bool simulate) noexcept {
    if (!CanPlay()) {
        StringView reason = "a Tryout session is already running";
        if (!levels_.Session().IsOpen()) {
            reason = "no level is open";
        } else if (playRequests_.IsRequested()) {
            reason = "Play is already requested";
        } else if (session_ && session_->State() == TryoutState::Stopping) {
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

Text ShellTryout::MakeWindowTitle() const noexcept {
    const Text netMode(TryoutStandaloneText);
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
        gameWindow_.Detach();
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
    if (!screen_ || !session_ || screen_->View() == nullptr ||
        ui::Application::Find(*screen_->View()) != &window.App()) {
        return;
    }

    if (fontContentSeen_ != windows_->FontContentRevision()) {
        fontContentSeen_ = windows_->FontContentRevision();
        screen_->InvalidateUiGlyphs();
    }

    // 게임 위젯의 그리기도 게임 코드다. 세션이 바쁘면(게임 프레임 안에서 연 창) 앞 그림을 둔다.
    (void)RunInSession(Delegate<void(Engine&)>::CreateLambda([this, &buffer](Engine&) noexcept {
        if (GameInstanceClient* client = session_->Client(); client != nullptr) {
            screen_->DrawUi(*client, buffer);
        }
    }));
}

void ShellTryout::OnTexturesUploaded(uint64 beforeUpload) noexcept {
    if (screen_) {
        screen_->NoteTexturesUploaded(beforeUpload);
    }
}

bool ShellTryout::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    return gameWindow_.ShouldClose(window);
}

Result<void> ShellTryout::OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept {
    if (!gameWindow_.IsOpen() || gameWindow_.Window() != &window) {
        return Result<void>::Success();
    }

    // 셸이 끝나며 남은 창을 닫는다. 세션은 이 객체의 소멸이 끝낸다.
    if (!closeRequested) {
        CloseGameWindow();
        return Result<void>::Success();
    }

    // 사용자가 창을 닫으면 세션을 끝낸다. 창은 세션이 끝날 때 닫는다(UE OnPIEWindowClosed).
    RequestStop();
    return Result<void>::Failure(ErrorCode::Busy);
}

void ShellTryout::OnWindowRemoved(ui::UiWindow& window) noexcept {
    gameWindow_.OnRemoved(window);
}

void ShellTryout::CloseScreen() noexcept {
    if (screen_) {
        screen_->Close();
    }

    CloseGameWindow();
}

void ShellTryout::CloseGameWindow() noexcept {
    if (const Optional<TryoutWindowPlacement> last = gameWindow_.Close(); last) {
        preferences_.StoreWindow(*last);
    }
}

void ShellTryout::RequestRestart() noexcept {
    CloseRestartNotice();
    if (!session_) {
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
    if (session_) {
        session_->RequestStop();
    }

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
    if (ticking_) {
        // 중첩 구간마다 한 번만 알린다(중첩 루프가 프레임마다 다시 부를 수 있다).
        if (!reentryReported_) {
            Log::Error(LogEditorFramework,
                       "The Tryout tick was re-entered from a nested shell frame; nested ticks "
                       "are skipped");
            reentryReported_ = true;
        }

        return;
    }

    if (screen_ && session_ && session_->WillStop()) {
        screen_->LeaveEjected();
    }

    ticking_ = true;
    TickSession();
    ticking_ = false;
    FollowWorld();
    if (ejectOnStart_) {
        ejectOnStart_ = false;
        StartEjected();
    }

    if (possessEjectRequested_) {
        possessEjectRequested_ = false;
        TogglePossession();
    }

    reentryReported_ = false;
}

void ShellTryout::TickSession() noexcept {
    // 저장 compile 결과 반영과 적용 결과 알림이다(32.98절 c-D2·c-D3 — RunFrame 밖, Play 앞).
    ApplySparksCompile();
    sparksReload_.Flush();
    if (playRequests_.IsRequested() || session_) {
        // 세션 시작(BeginPlay)·프레임·끝의 게임 코드는 미리보기 언어로 푼다(Localization 8.4절
        // LZ3f3). 세션이 없는 프레임의 pending 적용과 셸 UI는 이 범위 밖이다.
        const TextContextProviderScope previewText(TryoutTextProvider(preview_));
        TickPlayRequest();

        if (session_) {
            // RunFrame·끝(Shutdown)은 Tryout 설정 묶음 안이다(STD218).
            tryoutSettings_.Run([this]() noexcept {
                if (session_->WillStop()) {
                    if (Engine* engine = session_->GetEngine(); engine != nullptr) {
                        sessionExtensions_.NotifyEnding(*engine);
                    }

                    CloseScreen();
                }

                (void)session_->Step();
                gameWindow_.Tick();
                if (screen_ && CanStop()) {
                    screen_->Update(*session_->Client());
                }
            });
            const TryoutState state = session_->State();
            if (state == TryoutState::Stopped || state == TryoutState::Failed) {
                // 게임 시작 설명·설정 문맥은 세션을 부순 뒤 놓는다(client가 그 문자열을, Engine이
                // 문맥을 가리켰다 — 35.15절 1).
                ReleaseSession();
                // 재시작은 세션을 놓은 다음 Tick에 Play다(c-D4).
                if (playRequests_.TakeRestart()) {
                    RequestPlay(simulate_);
                }
            }

            return;
        }
    }

    ApplyPendingWork();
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

void ShellTryout::StartSession() noexcept {
    // 세션이 없을 때만 시작한다(게임 시작 설명을 바꾸면 살아 있는 client가 가리키는 문자열이
    // 매달린다 — 35.15절 1). Play는 세션이 없을 때만 켜지므로 여기 오면 호출 순서 오류다.
    if (session_) {
        Log::Error(LogEditorFramework, "Play is ignored: Tryout session {Id} is still running",
                   session_->Id());
        return;
    }

    EditorLevelSession& level = levels_.Session();
    World* edit = level.GetWorld();
    if (!level.IsOpen() || edit == nullptr) {
        Log::Info(LogEditorFramework, "Play is ignored: the level closed before Tryout started");
        return;
    }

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

    // 원인 Error는 실패한 쪽이 남겼다 — 여기서는 알림만 띄운다.
    TryoutLevelBody body(allocator_);
    if (auto synced = SyncLevelsForTryout(*edit); !synced) {
        NotifyStartFailed(synced.Error());
        return;
    }

    if (auto encoded =
            EncodeLevelForTryout(allocator_, *edit, level.Level(), body, &levels_.Hooks());
        !encoded) {
        NotifyStartFailed(encoded.Error());
        return;
    }

    if (preferences_.Read().worldStreaming) {
        if (auto encoded = EncodeLevelStreamingForTryout(allocator_, *edit, level.Level(),
                                                         levels_.Hooks(), levels_.Packages(), body);
            !encoded) {
            NotifyStartFailed(encoded.Error());
            return;
        }
    }

    // 엔진 묶음은 셸이 하나 쥔다(STD175 — Stop마다 묶음 모듈이 내려가지 않게).
    if (!engineGroupHeld_) {
        const ModuleLoadReport started = modules_.StartEngineGroup();
        if (!started.IsOk()) {
            Log::Error(LogEditorFramework,
                       "Tryout engine modules could not start ({Code}): {Module} failed at "
                       "{Stage}: {Message}",
                       ModuleLoadCodeName(started.code), StringView(started.failed),
                       StringView(started.stage), StringView(started.message));
            NotifyStartFailed(started.error != ErrorCode::None ? started.error
                                                               : ErrorCode::DependencyFailed);
            return;
        }

        engineGroupHeld_ = true;
    }

    // 게임 미리보기 언어를 고른다(Localization 8.4절 LZ3f3 — 시작 때 한 번, UE PIE 시작과 같다).
    // 쓸 수 없는 값은 Warning 뒤 원문이고, 원문도 고르지 못하면(할당 실패) Error를 남기고 시작하지
    // 않는다.
    if (preview_ != nullptr) {
        const StringView setting =
            settings_ != nullptr ? ReadPreviewCultureSetting(*settings_) : StringView();
        if (auto chosen = ApplyPreviewCulture(*preview_, setting); !chosen) {
            NotifyStartFailed(chosen.Error());
            return;
        }
    }

    String mapName(allocator_);
    if (auto named = levels_.LevelName(mapName); !named) {
        Log::Warning(LogEditorFramework,
                     "The Tryout map name could not be made ({Error}); using the default name",
                     ErrorCodeName(named.Error()));
        mapName.Clear();
    }

    // 게임 시작 설명이다(35장 35.15절 ST10f — 게임 실행 파일과 같은 BuildGameStartConfig). 세션이
    // 없으므로(맨 앞에서 확인) 앞 설명을 바꿔도 가리키는 client가 없다.
    auto start = UniquePtr<GameStartConfig>::TryMake(allocator_, allocator_);
    if (!start) {
        Log::Error(LogEditorFramework,
                   "The Tryout game start description could not be made ({Error})",
                   ErrorCodeName(start.Error()));
        NotifyStartFailed(start.Error());
        return;
    }

    start_ = Move(start.Value());
    // Sparks 프로그램이다(ScriptRuntime 35장 32.93절 f-D1): 목록 경로는 부팅 값이라 Tryout 설정
    // 문맥의 봉인 전에 Session 대입으로 넣는다(설계 리뷰 M1). Tryout 설정 문맥도 여기서 세운다
    // (STD218 — 원인 Error는 boot 함수가 남겼다).
    // 저장 감시가 지금 소스 상태를 알면 훑지 않는다(32.97절 b-D8).
    const SparksSourceScan* known =
        sparksSave_ != nullptr && sparksSave_->KnowsSources() ? &sparksSave_->LastScan() : nullptr;
    ShellTryoutSparks sparks(allocator_, scripts_, known, &ShellTryout::NotifySparks, this);
    if (!sparks.Boot(tryoutSettings_)) {
        start_.Reset();
        NotifyStartFailed(ErrorCode::DependencyFailed);
        return;
    }

    config::ConfigContext* tryoutContext = TryoutSettings();

    const config::ConfigContext* startSettings =
        tryoutContext != nullptr ? tryoutContext : settings_;
    const StringView projectDirectory =
        layout_.HasMount(AssetMount::Game) ? layout_.Root() : StringView();
    // 실패는 BuildGameStartConfig가 단계 이름과 함께 Error로 남긴다(엔진 런타임 40장 ERD136 —
    // 호출자는 다시 기록하지 않는다, 35.15절 4). Tryout 설정 묶음 안에서 읽는다(39.3절 4 세부 5).
    Array<StringView> pluginDirectories(allocator_);
    if (auto listed = plugins_.AppendDirectories(pluginDirectories); !listed) {
        Log::Error(LogEditorFramework,
                   "The plugin folders for the Tryout game could not be listed ({Error})",
                   ErrorCodeName(listed.Error()));
        ReleaseSession();
        NotifyStartFailed(listed.Error());
        return;
    }

    Result<void> built = Result<void>::Success();
    tryoutSettings_.Run(
        [this, &built, &pluginDirectories, startSettings, projectDirectory]() noexcept {
            built = BuildGameStartConfig({.settings = startSettings,
                                          .netMode = NetMode::Standalone,
                                          .engineDirectory = layout_.EngineDirectory(),
                                          .projectDirectory = projectDirectory,
                                          .pluginDirectories = pluginDirectories.View()},
                                         *start_);
        });
    if (!built) {
        ReleaseSession();
        NotifyStartFailed(built.Error());
        return;
    }

    // 편집 레벨을 연다(UE PIE는 설정의 기본 맵이 아니라 지금 편집 맵이다 — 세션이 mapName을 쓴다).
    start_->Game().defaultMap.name = StringView();
    if (simulate_) {
        start_->Game().defaultMap.options = SimulateMapOptions;
    }

    auto made = UniquePtr<TryoutSession>::TryMake(allocator_, allocator_);
    if (!made) {
        Log::Error(LogEditorFramework, "The Tryout session could not be made ({Error})",
                   ErrorCodeName(made.Error()));
        ReleaseSession();
        NotifyStartFailed(made.Error());
        return;
    }

    session_ = Move(made.Value());
    TryoutGameScreenArgs screenArgs = screenArgs_;
    screenArgs.input = {.session = this, .commands = commands_, .pollGamepads = true};
    screenArgs.ui.assets = sceneConnection_ != nullptr ? sceneConnection_->UiAssets() : nullptr;
    const TryoutPlaySettings play = preferences_.Read();
    const bool newWindow =
        !simulate_ && play.lastPlayMode == TryoutPlayMode::NewWindow && windows_ != nullptr;
    if (newWindow) {
        const Result<void> opened = gameWindow_.Open(
            *windows_, {.settings = play, .title = MakeWindowTitle(), .commands = commands_});
        if (!opened) {
            Log::Error(LogEditorFramework, "The Tryout window could not be opened ({Error})",
                       ErrorCodeName(opened.Error()));
            ReleaseSession();
            NotifyStartFailed(opened.Error());
            return;
        }

        screenArgs.viewports = &gameWindow_.Viewports();
    }

    // 새 창에는 게임만 있으므로 안내 글을 두지 않는다(UE는 SLevelViewport만 그 글을 보인다).
    if (play.showMouseControlLabel && !newWindow) {
        screenArgs.mouseHint = {.shaper = screenArgs.ui.shaper,
                                .commands = commands_,
                                .position = play.mouseControlLabelPosition};
    }

    auto screen = UniquePtr<TryoutGameScreen>::TryMake(allocator_, allocator_, screenArgs);
    if (!screen) {
        Log::Error(LogEditorFramework, "The Tryout game view could not be made ({Error})",
                   ErrorCodeName(screen.Error()));
        ReleaseSession();
        NotifyStartFailed(screen.Error());
        return;
    }

    screen_ = Move(screen.Value());
    TryoutStartArgs args;
    args.hooks = screen_.Get();
    args.modules = &modules_;
    // Tryout 설정 문맥이다(STD218 — 없으면 null, CVar·프로젝트 설정 기본값으로 돈다).
    args.settings = tryoutContext;
    if (auto collected = CollectSubsystems(sparks); !collected) {
        Log::Error(LogEditorFramework, "The Tryout engine subsystems could not be listed ({Error})",
                   ErrorCodeName(collected.Error()));
        ReleaseSession();
        NotifyStartFailed(collected.Error());
        return;
    }

    args.subsystems = engineSubsystems_.View();
    args.game = start_->Game();
    // 게임 화면 UI(GameViewportUiSubsystem)와 짝인 플레이어 Subsystem이다. 모듈이 내놓은 것은
    // GameInstance가 뒤에 더한다.
    static const LocalPlayerSubsystemType PlayerSubsystems[] = {
        MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};
    args.game.localPlayerSubsystems = PlayerSubsystems;
    args.fixedFrameDeltaSeconds = fixedFrameDeltaSeconds_;
    args.sessionId = nextSessionId_++;
    args.mapName = mapName.View();
    // Tryout Engine은 셸 이름 pool을 빌린다(40.12절 SN1a).
    args.names = &levels_.Names();
    // 편집 World와 같은 셸 태그 사전이다(40.12절 SN1b — 없으면 Engine이 C++ 선언만으로 빌드).
    args.tags = levels_.Tags();
    // Engine 초기화는 Tryout 설정 묶음 안이다(STD218).
    Result<void> started = Result<void>::Success();
    tryoutSettings_.Run([this, &args, &body, &started]() noexcept {
        started = session_->Start(Move(args), Move(body));
    });
    if (!started) {
        NotifyStartFailed(started.Error());
        // 실패 정리가 남았으면(Stopping) Tick이 마저 돌린다.
        if (session_->State() != TryoutState::Stopping) {
            ReleaseSession();
        }

        return;
    }

    // 새 세션은 새 목록을 읽었다 — 앞 세션의 재시작 알림을 닫는다(32.101절 S2). 적용 결과
    // 관찰자를 건다(32.98절 c-D3 — Engine 호출은 Tryout 설정 묶음 안).
    CloseRestartNotice();
    const bool scripts = sparks.Scripts();
    const bool focusGame = play.gameGetsMouseControl && !simulate_;
    tryoutSettings_.Run([this, scripts, focusGame]() noexcept {
        sparksReload_.OnSessionStarted(*session_, scripts);
        sessionExtensions_.NotifyStarted(*session_->GetEngine());
        if (auto opened = screen_->Open(*session_->Client()); !opened) {
            Log::Error(LogEditorFramework,
                       "The Tryout game view could not be opened ({Error}); the game runs without "
                       "a view",
                       ErrorCodeName(opened.Error()));
        }

        if (focusGame) {
            screen_->Input().FocusGameWhenShown();
        }

        screen_->Update(*session_->Client());
    });
    ejectOnStart_ = simulate_;
}

Result<void> ShellTryout::CollectSubsystems(const ShellTryoutSparks& sparks) noexcept {
    engineSubsystems_.Clear();
    Result<void> added = Result<void>::Success();
    // 설정 문맥이 있고 에디터 에셋 소스가 돌면 EngineAssets가 그 소스로 에셋을 읽는다(39.3절 4 —
    // EngineAssets는 설정 문맥이 필수, 소스가 없으면 쿠킹 루트가 없는 개발 트리에서 시작이
    // 실패한다).
    if (TryoutSettings() != nullptr && assetSource_ != nullptr && assetSource_->IsRunning()) {
        added = engineSubsystems_.TryPushBack(EngineAssetsSubsystemType());
        // 게임 기능은 에셋으로 켜진다(Docs/Design/ModularGameplay 6.7절). 목록은 셸이 호스트
        // 서비스에 올린 것이다.
        if (added) {
            added = engineSubsystems_.TryPushBack(GameFeatureSubsystem::Type());
        }
    }

    // 게임 World의 장면은 셸 연결로 그린다(53.2절 STD381 — 연결은 게임 화면의 hook이 붙인다).
    if (added && screenArgs_.scenes != nullptr && screenArgs_.scenes->IsSceneConnected()) {
        added = engineSubsystems_.TryPushBack(RenderSceneEngineSubsystemType());
    }

    // 게임 UI와 게임 입력의 길이다(53.5절).
    if (added) {
        added = engineSubsystems_.TryPushBack(
            MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi"));
    }

    // 저장은 프로젝트의 Saved/SaveGames에 쓴다(SaveGame SV-D8). 설정 문맥이 필수다.
    if (added && TryoutSettings() != nullptr) {
        added = engineSubsystems_.TryPushBack(SaveGameSubsystem::Type());
        if (added) {
            added = engineSubsystems_.TryPushBack(WorldSaveEngineSubsystem::Type());
        }
    }

    // Sparks 프로그램을 돌리는 Engine Subsystem이다(e-D1). World 서비스는 ScriptWorld 모듈이 World
    // catalog로 준다(게임 시작 설명의 모듈 Subsystem — f-D1).
    if (added) {
        added = sparks.AddEngineSubsystems(engineSubsystems_);
    }

    if (added) {
        added = sessionExtensions_.Collect(engineSubsystems_);
    }

    return added;
}

void ShellTryout::ApplySparksCompile() noexcept {
    if (sparksSave_ == nullptr || sparksSave_->CompileCount() == seenSparksCompiles_) {
        return;
    }

    seenSparksCompiles_ = sparksSave_->CompileCount();
    const ProjectRebuildState result = sparksSave_->LastResult();
    TryoutSession* session = session_.Get();
    // ReloadProgram은 Tryout Engine 호출이다(lane 안 — STD218, RunFrame 밖 — STD180).
    tryoutSettings_.Run(
        [this, result, session]() noexcept { sparksReload_.OnCompileFinished(result, session); });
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

config::ConfigContext* ShellTryout::TryoutSettings() const noexcept {
    return tryoutSettings_.Context();
}

void ShellTryout::ReleaseSession() noexcept {
    // 같은 Step에서 끝난 세션의 적용 결과도 알린다(32.101절 N1 — 재시작 알림은 띄우지 않는다).
    // 열린 재시작 알림은 끝난 세션의 것이다(S2).
    sparksReload_.OnSessionEnded();
    CloseRestartNotice();
    possessEjectRequested_ = false;
    CloseScreen();
    session_.Reset();
    screen_.Reset();
    start_.Reset();
    sessionExtensions_.Clear();
    tryoutSettings_.Release();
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
