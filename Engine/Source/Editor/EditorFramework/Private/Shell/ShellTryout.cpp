#include "ShellTryout.h"

#include "ShellLevels.h"
#include "ShellPreviewText.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Engine/PendingWorkRegistry.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// Tryout 시작 실패 알림 글이다(35.13절 3).
constexpr TextLiteral TryoutStartFailedText =
    Loc("Shell.Tryout.StartFailed", "Tryout could not start");
// 시작 실패 알림이 남는 시간(초)이다(사용자 파일 실패 알림과 같다).
constexpr float TryoutStartFailedExpire = 6.0f;

} // namespace

ShellTryout::ShellTryout(Allocator& allocator, ModuleLoader& modules, ShellLevels& levels,
                         EditorNotifications& notifications, const config::ConfigContext* settings,
                         const ProjectLayout& layout, TextService* preview) noexcept
    : allocator_(allocator), modules_(modules), levels_(levels), notifications_(notifications),
      preview_(preview), settings_(settings), layout_(layout) {
    // 레벨 재료의 New Level·Open Level 켜짐이 Tryout 상태를 본다(38장 세부 4).
    levels_.SetTryout(this);
}

ShellTryout::~ShellTryout() noexcept {
    levels_.SetTryout(nullptr);
    if (listening_) {
        levels_.Session().RemoveListener(*this);
    }

    if (auto app = app_.Lock(); app && *app && commands_) {
        (*app)->RemoveWindowCommands(*commands_);
    }

    // 셸 종료는 세션을 그 자리에서 끝낸다(35.13절 4 — 셸 프레임 밖, RunFrame 밖이다).
    if (session_) {
        // 게임 코드(EndPlay)는 미리보기 언어로 돈다(Localization 8.4절 LZ3f3).
        const TextContextProviderScope previewText(TryoutTextProvider(preview_));
        session_->RequestStop();
        // 끝나지 않으면(Stopping) 세션 소멸자가 Warning과 함께 Shutdown한다 — 여기서 다시
        // 남기지 않는다.
        (void)session_->Step();
        session_.Reset();
        start_.Reset();
    }

    if (engineGroupHeld_) {
        modules_.ShutdownEngineGroup();
    }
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
    const auto running = [self]() noexcept { return self->CanStop(); };
    const auto paused = [self]() noexcept { return self->IsPaused(); };
    const auto playing = [self]() noexcept { return self->CanStop() && !self->IsPaused(); };
    auto mapped = list.Value()->Map(
        PlayWorldPlayCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RequestPlay(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanPlay(); }),
         .isVisible =
             Delegate<bool()>::CreateLambda([self]() noexcept { return !self->HasSession(); })});
    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldStopCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RequestStop(); }),
             .canExecute = Delegate<bool()>::CreateLambda(running)});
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
             .canExecute = Delegate<bool()>::CreateLambda(paused),
             .isVisible = Delegate<bool()>::CreateLambda(paused)});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            PlayWorldSkipCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Skip(); }),
             .canExecute = Delegate<bool()>::CreateLambda(paused)});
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
    return levels_.Session().IsOpen() && !session_ && !playRequested_;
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
    SetPaused(false);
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

void ShellTryout::RequestPlay() noexcept {
    if (!CanPlay()) {
        StringView reason = "a Tryout session is already running";
        if (!levels_.Session().IsOpen()) {
            reason = "no level is open";
        } else if (playRequested_) {
            reason = "Play is already requested";
        } else if (session_ && session_->State() == TryoutState::Stopping) {
            reason = "the previous Tryout session is still stopping";
        }

        Log::Info(LogEditorFramework, "Play is ignored: {Reason}", reason);
        return;
    }

    playRequested_ = true;
    // 이번 Step의 유휴 대기 상한은 입력 처리 전에 정해졌으므로 깨워 다음 셸 프레임을 바로 돈다.
    platform::WakeMessageWait();
}

void ShellTryout::RequestStop() noexcept {
    playRequested_ = false;
    if (session_) {
        session_->RequestStop();
    }
}

void ShellTryout::OnLevelChanged(EditorLevelSession&) noexcept {
    // 레벨이 바뀌면 세션을 끝낸다(UE도 맵이 바뀌면 PIE를 끝낸다). Engine은 다음 Tick에 부순다 —
    // 편입한 사본은 편집 World를 가리키지 않는다(35.13절 4).
    if (playRequested_ || CanStop()) {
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

    ticking_ = true;
    TickSession();
    ticking_ = false;
    reentryReported_ = false;
}

void ShellTryout::TickSession() noexcept {
    if (playRequested_ || session_) {
        // 세션 시작(BeginPlay)·프레임·끝의 게임 코드는 미리보기 언어로 푼다(Localization 8.4절
        // LZ3f3). 세션이 없는 프레임의 pending 적용과 셸 UI는 이 범위 밖이다.
        const TextContextProviderScope previewText(TryoutTextProvider(preview_));
        if (playRequested_) {
            playRequested_ = false;
            StartSession();
        }

        if (session_) {
            (void)session_->Step();
            const TryoutState state = session_->State();
            if (state == TryoutState::Stopped || state == TryoutState::Failed) {
                // 게임 시작 설명은 세션을 부순 뒤 놓는다(client가 그 문자열을 가리켰다 — 35.15절
                // 1).
                session_.Reset();
                start_.Reset();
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

    if (auto encoded = EncodeLevelForTryout(allocator_, *edit, level.Level(), body); !encoded) {
        NotifyStartFailed(encoded.Error());
        return;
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
        if (auto chosen = ApplyPreviewCulture(*preview_, ReadPreviewCultureSetting()); !chosen) {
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
    const StringView projectDirectory =
        layout_.HasMount(AssetMount::Game) ? layout_.Root() : StringView();
    // 설정 절이 없는 NotFound는 BuildGameStartConfig가 Error로 남긴다(다시 기록하지 않는다). 그
    // 밖의 오류(할당 실패)는 Build가 기록하지 않아 여기서 남긴다(35.15절 4).
    if (auto built = BuildGameStartConfig({.settings = settings_,
                                           .netMode = NetMode::Standalone,
                                           .engineDirectory = layout_.EngineDirectory(),
                                           .projectDirectory = projectDirectory,
                                           // 플러그인 폴더는 아직 없다(35.15절 1).
                                           .pluginDirectories = {}},
                                          *start_);
        !built) {
        if (built.Error() != ErrorCode::NotFound) {
            Log::Error(LogEditorFramework,
                       "The Tryout game start description could not be built ({Error})",
                       ErrorCodeName(built.Error()));
        }

        start_.Reset();
        NotifyStartFailed(built.Error());
        return;
    }

    // 편집 레벨을 연다(UE PIE는 설정의 기본 맵이 아니라 지금 편집 맵이다 — 세션이 mapName을 쓴다).
    start_->Game().defaultMap.name = StringView();

    auto made = UniquePtr<TryoutSession>::TryMake(allocator_, allocator_);
    if (!made) {
        Log::Error(LogEditorFramework, "The Tryout session could not be made ({Error})",
                   ErrorCodeName(made.Error()));
        NotifyStartFailed(made.Error());
        return;
    }

    session_ = Move(made.Value());
    TryoutStartArgs args;
    args.modules = &modules_;
    // Tryout 설정 문맥은 아직 없다(35.13절 7 — CVar·프로젝트 설정 기본값으로 돈다).
    args.settings = nullptr;
    args.game = start_->Game();
    args.fixedFrameDeltaSeconds = fixedFrameDeltaSeconds_;
    args.sessionId = nextSessionId_++;
    args.mapName = mapName.View();
    if (auto started = session_->Start(Move(args), Move(body)); !started) {
        NotifyStartFailed(started.Error());
        // 실패 정리가 남았으면(Stopping) Tick이 마저 돌린다.
        if (session_->State() != TryoutState::Stopping) {
            session_.Reset();
            start_.Reset();
        }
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
