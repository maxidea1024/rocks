#include "TryoutPlayer.h"

#include "ShellAssetSource.h"
#include "ShellPreviewText.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <Gameplay/GameInstanceClient.h>
#include <Localization/TextContext.h>
#include <Projects/ProjectPluginSet.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>

namespace rocks::editor {

namespace {

// simulate로 시작한 맵의 options다. 플레이어가 폰 없이 구경만 한다(MapDesc::options).
constexpr StringView SimulateMapOptions = "?SpectatorOnly=1";

// 시작의 한 단계가 실패한 까닭을 남기고 그 오류를 돌려준다.
Result<void> FailStart(StringView what, ErrorCode error) noexcept {
    Log::Error(LogEditorFramework, "{What} ({Error})", what, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

TryoutPlayer::TryoutPlayer(Allocator& allocator, const TryoutPlayerServices& services) noexcept
    : allocator_(allocator), services_(services), world_(allocator, *this, &services.level),
      settings_(allocator, services.settings, services.settingsBoot), subsystems_(allocator),
      extensions_(allocator, services.extensions), window_(allocator) {
}

TryoutPlayer::~TryoutPlayer() noexcept = default;

Result<void> TryoutPlayer::Start(TryoutPlayerStart&& start, TryoutLevelBody&& body) noexcept {
    // 게임 시작 설명을 바꾸면 살아 있는 client가 가리키는 문자열이 매달린다(35.15절 1).
    if (session_) {
        Log::Error(LogEditorFramework, "Play is ignored: Tryout session {Id} is still running",
                   session_->Id());
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 게임 코드(BeginPlay)는 미리보기 언어로 푼다(Localization 8.4절 LZ3f3).
    const TextContextProviderScope previewText(TryoutTextProvider(services_.preview));
    // Sparks 목록 경로는 부팅 값이라 설정 문맥을 봉인하기 전에 넣는다(ScriptRuntime 32.93절
    // f-D1). 원인은 boot 함수가 남긴다.
    ShellTryoutSparks sparks(allocator_, services_.scripts, start.knownSources, start.notifySparks,
                             start.notifyState);
    Result<void> made = sparks.Boot(settings_) ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::DependencyFailed);
    if (made) {
        made = MakeGame(start);
    }

    const ShellSceneRendering* const scenes = start.screen.scenes;
    const bool debugsScripts = start.debugsScripts;
    if (made) {
        made = MakeScreen(start);
    }

    if (made) {
        made = CollectSubsystems(sparks, scenes, debugsScripts);
        if (!made) {
            made = FailStart("The Tryout engine subsystems could not be listed", made.Error());
        }
    }

    if (made) {
        made = StartSession(start, Move(body));
    }

    if (!made) {
        // 실패 정리가 남았으면(Stopping) Step이 마저 돌린다.
        if (!session_ || session_->State() != TryoutState::Stopping) {
            Release();
        }

        return made;
    }

    scripts_ = sparks.Scripts();
    const bool focusGame = start.play.gameGetsMouseControl && !start.simulate;
    settings_.Run([this, focusGame]() noexcept {
        extensions_.NotifyStarted(*session_->GetEngine());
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
    return Result<void>::Success();
}

Result<void> TryoutPlayer::MakeGame(const TryoutPlayerStart& start) noexcept {
    auto game = UniquePtr<GameStartConfig>::TryMake(allocator_, allocator_);
    if (!game) {
        return FailStart("The Tryout game start description could not be made", game.Error());
    }

    Array<StringView> pluginDirectories(allocator_);
    if (auto listed = services_.plugins.AppendDirectories(pluginDirectories); !listed) {
        return FailStart("The plugin folders for the Tryout game could not be listed",
                         listed.Error());
    }

    // 게임 실행 파일과 같은 설명을 만든다(35.15절 ST10f). 원인은 BuildGameStartConfig가 남긴다.
    game_ = Move(game.Value());
    const ProjectLayout& layout = services_.layout;
    const GameStartSources args{
        .settings = Settings() != nullptr ? Settings() : services_.settings,
        .netMode = NetMode::Standalone,
        .engineDirectory = layout.EngineDirectory(),
        .projectDirectory = layout.HasMount(AssetMount::Game) ? layout.Root() : StringView(),
        .pluginDirectories = pluginDirectories.View()};
    Result<void> built = Result<void>::Success();
    settings_.Run([this, &built, &args]() noexcept { built = BuildGameStartConfig(args, *game_); });
    if (!built) {
        return built;
    }

    // 설정의 기본 맵이 아니라 편집하던 맵을 연다(세션이 mapName을 쓴다).
    game_->Game().defaultMap.name = StringView();
    if (start.simulate) {
        game_->Game().defaultMap.options = SimulateMapOptions;
    }

    return Result<void>::Success();
}

Result<void> TryoutPlayer::MakeScreen(TryoutPlayerStart& start) noexcept {
    TryoutGameScreenArgs& args = start.screen;
    args.worlds = &world_;
    args.startsEjected = start.simulate;
    args.input = {.session = this, .commands = start.commands, .pollGamepads = true};
    if (start.newWindow != nullptr) {
        const Result<void> opened =
            window_.Open(*start.newWindow, {.settings = start.play,
                                            .besidePrevious = start.besidePrevious,
                                            .previous = start.previousWindow,
                                            .title = Move(start.windowTitle),
                                            .commands = start.commands});
        if (!opened) {
            return FailStart("The Tryout window could not be opened", opened.Error());
        }

        args.viewports = &window_.Viewports();
    } else if (start.play.showMouseControlLabel && !start.besidePrevious) {
        // 새 창에는 게임만 있으므로 안내 글을 두지 않는다(UE는 SLevelViewport만 그 글을 보인다).
        // 둘째 플레이어부터는 창 없이 도는 시험에서도 두지 않는다(STD386).
        args.mouseHint = {.shaper = args.ui.shaper,
                          .commands = start.commands,
                          .position = start.play.mouseControlLabelPosition};
    }

    auto screen = UniquePtr<TryoutGameScreen>::TryMake(allocator_, allocator_, args);
    if (!screen) {
        return FailStart("The Tryout game view could not be made", screen.Error());
    }

    screen_ = Move(screen.Value());
    return Result<void>::Success();
}

Result<void> TryoutPlayer::CollectSubsystems(const ShellTryoutSparks& sparks,
                                             const ShellSceneRendering* scenes,
                                             bool debugsScripts) noexcept {
    subsystems_.Clear();
    Result<void> added = Result<void>::Success();
    // 설정 문맥이 있고 에디터 에셋 소스가 돌면 EngineAssets가 그 소스로 에셋을 읽는다(39.3절 4 —
    // EngineAssets는 설정 문맥이 필수, 소스가 없으면 쿠킹 루트가 없는 개발 트리에서 시작이
    // 실패한다).
    if (Settings() != nullptr && services_.assetSource != nullptr &&
        services_.assetSource->IsRunning()) {
        added = subsystems_.TryPushBack(EngineAssetsSubsystemType());
        // 게임 기능은 에셋으로 켜진다(Docs/Design/ModularGameplay 6.7절). 목록은 셸이 호스트
        // 서비스에 올린 것이다.
        if (added) {
            added = subsystems_.TryPushBack(GameFeatureSubsystem::Type());
        }
    }

    // 게임 World의 장면은 셸 연결로 그린다(53.2절 STD381 — 연결은 게임 화면의 hook이 붙인다).
    if (added && scenes != nullptr && scenes->IsSceneConnected()) {
        added = subsystems_.TryPushBack(RenderSceneEngineSubsystemType());
    }

    // 게임 UI와 게임 입력의 길이다(53.5절).
    if (added) {
        added = subsystems_.TryPushBack(
            MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi"));
    }

    // 저장은 프로젝트의 Saved/SaveGames에 쓴다(SaveGame SV-D8). 설정 문맥이 필수다.
    if (added && Settings() != nullptr) {
        added = subsystems_.TryPushBack(SaveGameSubsystem::Type());
        if (added) {
            added = subsystems_.TryPushBack(WorldSaveEngineSubsystem::Type());
        }
    }

    // Sparks 프로그램을 돌리는 Engine Subsystem이다(e-D1). World 서비스는 ScriptWorld 모듈이 World
    // catalog로 준다(게임 시작 설명의 모듈 Subsystem — f-D1).
    if (added) {
        added = sparks.AddEngineSubsystems(subsystems_, debugsScripts);
    }

    if (added) {
        added = extensions_.Collect(subsystems_);
    }

    return added;
}

Result<void> TryoutPlayer::StartSession(const TryoutPlayerStart& start,
                                        TryoutLevelBody&& body) noexcept {
    auto made = UniquePtr<TryoutSession>::TryMake(allocator_, allocator_);
    if (!made) {
        return FailStart("The Tryout session could not be made", made.Error());
    }

    session_ = Move(made.Value());
    TryoutStartArgs args;
    args.hooks = screen_.Get();
    args.modules = &services_.modules;
    // 설정 문맥이 없으면 CVar와 프로젝트 설정의 기본값으로 돈다(STD218).
    args.settings = Settings();
    args.subsystems = subsystems_.View();
    args.game = game_->Game();
    // 게임 화면 UI(GameViewportUiSubsystem)와 짝인 플레이어 Subsystem이다. 모듈이 내놓은 것은
    // GameInstance가 뒤에 더한다.
    static const LocalPlayerSubsystemType PlayerSubsystems[] = {
        MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};
    args.game.localPlayerSubsystems = PlayerSubsystems;
    args.fixedFrameDeltaSeconds = start.fixedFrameDeltaSeconds;
    args.sessionId = start.sessionId;
    sessionId_ = start.sessionId;
    args.mapName = start.mapName;
    // 이름 pool과 태그 사전은 편집 World와 같은 셸의 것이다(40.12절 SN1a·SN1b).
    args.names = &services_.names;
    args.tags = services_.tags;
    args.packages = start.packages;
    Result<void> started = Result<void>::Success();
    settings_.Run([this, &args, &body, &started]() noexcept {
        started = session_->Start(Move(args), Move(body));
    });
    return started;
}

void TryoutPlayer::RequestStop() noexcept {
    if (session_) {
        session_->RequestStop();
    }
}

void TryoutPlayer::LeaveEndingGame() noexcept {
    if (screen_ && session_ && session_->WillStop()) {
        screen_->LeaveEjected();
    }
}

void TryoutPlayer::Step() noexcept {
    if (!session_) {
        return;
    }

    // 게임 프레임과 끝(EndPlay)의 코드는 미리보기 언어로 푼다.
    const TextContextProviderScope previewText(TryoutTextProvider(services_.preview));
    settings_.Run([this]() noexcept {
        if (session_->WillStop()) {
            PrepareEnding();
        }

        (void)session_->Step();
        window_.Tick();
        if (screen_ && IsRunning()) {
            screen_->Update(*session_->Client());
        }
    });
    const TryoutState state = session_->State();
    if (state == TryoutState::Stopped || state == TryoutState::Failed) {
        Release();
    }
}

void TryoutPlayer::Finish() noexcept {
    if (!session_) {
        return;
    }

    const TextContextProviderScope previewText(TryoutTextProvider(services_.preview));
    if (screen_) {
        screen_->LeaveEjected();
    }

    session_->RequestStop();
    // 끝나지 않으면(Stopping) 세션 소멸자가 Warning과 함께 Shutdown한다. 여기서 다시 남기지
    // 않는다.
    services_.activity.inSession = true;
    settings_.Run([this]() noexcept {
        PrepareEnding();
        (void)session_->Step();
        session_.Reset();
    });
    services_.activity.inSession = false;
    Release();
    FollowWorld();
}

void TryoutPlayer::PrepareEnding() noexcept {
    if (Engine* const engine = session_->GetEngine(); engine != nullptr) {
        extensions_.NotifyEnding(*engine);
    }

    CloseScreen();
}

void TryoutPlayer::CloseScreen() noexcept {
    if (screen_) {
        screen_->Close();
    }

    CloseWindow();
}

void TryoutPlayer::CloseWindow() noexcept {
    if (const Optional<TryoutWindowPlacement> last = window_.Close();
        last && windowClosed_.IsBound()) {
        windowClosed_.Execute(*last);
    }
}

void TryoutPlayer::Release() noexcept {
    CloseScreen();
    session_.Reset();
    screen_.Reset();
    game_.Reset();
    extensions_.Clear();
    settings_.Release();
    scripts_ = false;
    fontContentSeen_ = 0;
}

void TryoutPlayer::SetPaused(bool paused, bool takesFocus) noexcept {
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

    if (paused) {
        screen_->Input().ReleaseToEditor();
    } else if (takesFocus) {
        screen_->Input().FocusGame();
    }
}

void TryoutPlayer::AdvanceFrame() noexcept {
    if (auto requested = session_->RequestSingleStep(); !requested) {
        Log::Warning(LogEditorFramework,
                     "Tryout session {Id} could not advance a single frame ({Error})",
                     session_->Id(), ErrorCodeName(requested.Error()));
    }
}

Result<void> TryoutPlayer::RunInSession(const Delegate<void(Engine&)>& run) noexcept {
    if (services_.activity.IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Engine* const engine = IsRunning() && !session_->WillStop() ? session_->GetEngine() : nullptr;
    if (engine == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    services_.activity.inSession = true;
    // 게임 코드는 Step과 같은 언어로 푼다.
    const TextContextProviderScope previewText(TryoutTextProvider(services_.preview));
    settings_.Run([&run, engine]() noexcept { run.Execute(*engine); });
    services_.activity.inSession = false;
    return Result<void>::Success();
}

void TryoutPlayer::DrawUi(ui::UiWindow& window, ui::UiDrawBuffer& buffer,
                          uint64 fontRevision) noexcept {
    const ui::Element* const scene = screen_ && session_ ? screen_->SceneElement() : nullptr;
    if (scene == nullptr || ui::Application::Find(*scene) != &window.App()) {
        return;
    }

    if (fontContentSeen_ != fontRevision) {
        fontContentSeen_ = fontRevision;
        screen_->InvalidateUiGlyphs();
    }

    // 게임 위젯의 그리기도 게임 코드다. 게임이 바쁘면(게임 프레임 안에서 연 창) 앞 그림을 둔다.
    (void)RunInSession(Delegate<void(Engine&)>::CreateLambda([this, &buffer](Engine&) noexcept {
        if (GameInstanceClient* client = session_->Client(); client != nullptr) {
            screen_->DrawUi(*client, buffer);
        }
    }));
}

} // namespace rocks::editor
