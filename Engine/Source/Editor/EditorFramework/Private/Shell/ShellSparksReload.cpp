#include "ShellSparksReload.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <Localization/Loc.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks::editor {

namespace {

// 반영 알림 글이다(32.98절 c-D6 — 부제는 실행 메시지).
constexpr TextLiteral SparksCompileFailedText =
    Loc("Shell.Tryout.SparksCompileFailed",
        "Sparks compile failed — the previous scripts keep running");
constexpr TextLiteral SparksReloadedText =
    Loc("Shell.Tryout.SparksReloaded", "Sparks scripts reloaded");
constexpr TextLiteral SparksReloadFailedText = Loc(
    "Shell.Tryout.SparksReloadFailed", "Sparks reload failed — the previous scripts keep running");
constexpr TextLiteral SparksReloadRejectedText =
    Loc("Shell.Tryout.SparksReloadRejected", "Sparks reload failed — previous revision kept");
constexpr TextLiteral SparksRestartText =
    Loc("Shell.Tryout.SparksRestart", "Restart Tryout to apply the Sparks changes");
// 요약 부제의 처음 byte 수다(넘으면 늘어난다).
constexpr usize SparksReloadSummaryBytes = 160;

} // namespace

ShellSparksReload::ShellSparksReload(Allocator& allocator, NotifyFunction notify,
                                     void* notifyState) noexcept
    : allocator_(allocator), notify_(notify), notifyState_(notifyState) {
}

void ShellSparksReload::OnSessionStarted(int32 player, TryoutSession& session,
                                         bool scripts) noexcept {
    Game& started = games_[player];
    started = Game{.owner = this, .scripts = scripts};
    if (!scripts) {
        return;
    }

    auto game = session.FindEngineSubsystem<ScriptGameSubsystem>();
    if (!game) {
        Log::Warning(LogSparksSave,
                     "Sparks reload results are not shown: the Tryout script service could not be "
                     "found ({Error})",
                     ErrorCodeName(game.Error()));
        return;
    }

    game.Value()->Session().SetReloadObserver(&ShellSparksReload::ObserveReload, &started);
}

void ShellSparksReload::OnSessionEnded() noexcept {
    bool restarts = false;
    for (Game& game : games_) {
        if (game.outcome != Outcome::Restart) {
            continue;
        }

        if (!restarts) {
            restarts = true;
            Log::Info(LogSparksSave,
                      "The Sparks changes will apply when Tryout starts again ({Reason})",
                      game.reason ? game.reason->View() : StringView());
        }

        game.outcome = Outcome::None;
    }

    Flush();
    for (Game& game : games_) {
        game = Game{};
    }
}

bool ShellSparksReload::OnCompileFinished(ProjectRebuildState result) noexcept {
    Flush();
    switch (result) {
    case ProjectRebuildState::Succeeded:
        return true;
    case ProjectRebuildState::Failed:
        // 진단 줄은 Output Log에 있다(LogSparksSave).
        Notify(SparksCompileFailedText, StringView(), true, false);
        return false;
    default:
        // 취소(다시 빌드가 그 Sparks 단계를 돈다)·돌지 않음은 할 일이 없다.
        return false;
    }
}

void ShellSparksReload::ReloadGame(int32 player, TryoutSession& session) noexcept {
    if (session.State() != TryoutState::Running) {
        return;
    }

    Game& slot = games_[player];
    if (!slot.scripts) {
        Note(slot, Outcome::Restart, "Tryout started without Sparks scripts");
        return;
    }

    auto game = session.FindEngineSubsystem<ScriptGameSubsystem>();
    if (!game) {
        Log::Warning(LogSparksSave,
                     "The Sparks scripts were not reloaded: the Tryout script service could not be "
                     "found ({Error})",
                     ErrorCodeName(game.Error()));
        return;
    }

    auto reloaded = game.Value()->ReloadProgram();
    if (reloaded) {
        // 적용은 다음 Tryout 프레임 끝이다 — 결과는 관찰자가 칸에 넣는다.
        return;
    }

    if (reloaded.Error() == ErrorCode::Unsupported) {
        // 모듈 없는 목록(패키지를 모두 지움)은 지금 session에 적용할 수 없다(f-D4).
        Note(slot, Outcome::Restart, "the Sparks program has no modules");
        return;
    }

    // 목록 읽기 실패 등 — 원인 Warning은 ScriptGame이 남겼다.
    Note(slot, Outcome::Failed, ErrorCodeName(reloaded.Error()));
}

void ShellSparksReload::Flush() noexcept {
    // 가장 무거운 결과를 낸 게임이다. 같으면 앞 플레이어다.
    const Game* worst = nullptr;
    ScriptReloadReport applied{};
    for (const Game& game : games_) {
        if (game.outcome == Outcome::None) {
            continue;
        }

        if (worst == nullptr || game.outcome > worst->outcome) {
            worst = &game;
        }

        // 모듈과 클래스는 같은 프로그램의 것이고 객체는 게임마다 다르다.
        applied.modules = math::Max(applied.modules, game.report.modules);
        applied.typeRevisions = math::Max(applied.typeRevisions, game.report.typeRevisions);
        applied.replacedObjects += game.report.replacedObjects;
        applied.regenerated += game.report.regenerated;
        applied.regenerationLost += game.report.regenerationLost;
    }

    if (worst == nullptr) {
        return;
    }

    const Outcome outcome = worst->outcome;
    for (Game& game : games_) {
        game.outcome = Outcome::None;
        game.report = {};
    }

    const StringView reason = worst->reason ? worst->reason->View() : StringView();
    switch (outcome) {
    case Outcome::Restart:
        Notify(SparksRestartText, reason, false, true);
        return;
    case Outcome::Rejected:
        Notify(SparksReloadRejectedText, reason, true, false);
        return;
    case Outcome::Failed:
        Notify(SparksReloadFailedText, reason, true, false);
        return;
    case Outcome::Reloaded:
    case Outcome::None:
        break;
    }

    // 바뀐 모듈이 없는 적용(주석만 고친 저장·같은 목록)은 알림 없이 한 줄이다(32.101절 N4).
    if (applied.modules == 0) {
        Log::Info(LogSparksSave, "The Sparks program did not change; nothing was reloaded");
        return;
    }

    StringBuilder<SparksReloadSummaryBytes> summary(allocator_);
    summary.AppendFormat("{} modules, {} class revisions, {} objects replaced, {} regenerated, {} "
                         "lost",
                         applied.modules, applied.typeRevisions, applied.replacedObjects,
                         applied.regenerated, applied.regenerationLost);
    // 요약을 짓지 못하면(할당 실패) 부제 없이 알린다.
    Notify(SparksReloadedText, summary.HasFailed() ? StringView() : summary.View(), false, false);
}

void ShellSparksReload::ObserveReload(void* context, const ScriptSessionReload& result) noexcept {
    Game& game = *static_cast<Game*>(context);
    game.owner->NoteReload(game, result);
}

void ShellSparksReload::NoteReload(int32 player, const ScriptSessionReload& result) noexcept {
    NoteReload(games_[player], result);
}

void ShellSparksReload::NoteReload(Game& game, const ScriptSessionReload& result) noexcept {
    const Outcome outcome = result.error == ErrorCode::None          ? Outcome::Reloaded
                            : result.error == ErrorCode::Unsupported ? Outcome::Restart
                                                                     : Outcome::Rejected;
    Note(game, outcome, result.reason);
    game.report = result.report;
}

void ShellSparksReload::Note(Game& game, Outcome outcome, StringView reason) noexcept {
    game.outcome = outcome;
    game.report = {};
    // 원인 사본을 쥐지 못하면 부제 없이 알린다(알림은 잃지 않는다 — c-D3).
    String copy(allocator_);
    game.reason = {};
    if (copy.TryAssign(reason)) {
        game.reason = Move(copy);
    }
}

bool ShellSparksReload::HasPendingResult() const noexcept {
    for (const Game& game : games_) {
        if (game.outcome != Outcome::None) {
            return true;
        }
    }

    return false;
}

void ShellSparksReload::Notify(const TextLiteral& text, StringView detail, bool failure,
                               bool restart) const noexcept {
    if (notify_ == nullptr) {
        return;
    }

    const SparksReloadNotice notice{
        .text = &text, .detail = detail, .failure = failure, .restart = restart};
    notify_(notice, notifyState_);
}

} // namespace rocks::editor
