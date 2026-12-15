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
    : allocator_(allocator), notify_(notify), notifyState_(notifyState), pendingReason_(allocator) {
}

void ShellSparksReload::OnSessionStarted(TryoutSession& session, bool scripts) noexcept {
    sessionScripts_ = scripts;
    pending_ = false;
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

    game.Value()->Session().SetReloadObserver(&ShellSparksReload::ObserveReload, this);
}

void ShellSparksReload::OnSessionEnded() noexcept {
    if (pending_ && pendingError_ == ErrorCode::Unsupported) {
        pending_ = false;
        Log::Info(LogSparksSave,
                  "The Sparks changes will apply when Tryout starts again ({Reason})",
                  pendingReason_.View());
    }

    Flush();
    sessionScripts_ = false;
    pending_ = false;
    pendingReason_.Clear();
}

void ShellSparksReload::OnCompileFinished(ProjectRebuildState result,
                                          TryoutSession* session) noexcept {
    switch (result) {
    case ProjectRebuildState::Succeeded:
        break;
    case ProjectRebuildState::Failed:
        // 진단 줄은 Output Log에 있다(LogSparksSave).
        Notify(SparksCompileFailedText, StringView(), true, false);
        return;
    default:
        // 취소(다시 빌드가 그 Sparks 단계를 돈다)·돌지 않음은 할 일이 없다.
        return;
    }

    if (session == nullptr || session->State() != TryoutState::Running) {
        return;
    }

    if (!sessionScripts_) {
        Notify(SparksRestartText, "Tryout started without Sparks scripts", false, true);
        return;
    }

    auto game = session->FindEngineSubsystem<ScriptGameSubsystem>();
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
        Notify(SparksRestartText, "the Sparks program has no modules", false, true);
        return;
    }

    // 목록 읽기 실패 등 — 원인 Warning은 ScriptGame이 남겼다.
    Notify(SparksReloadFailedText, ErrorCodeName(reloaded.Error()), true, false);
}

void ShellSparksReload::Flush() noexcept {
    if (!pending_) {
        return;
    }

    pending_ = false;
    if (pendingError_ == ErrorCode::Unsupported) {
        Notify(SparksRestartText, pendingReason_.View(), false, true);
        return;
    }

    if (pendingError_ != ErrorCode::None) {
        Notify(SparksReloadRejectedText, pendingReason_.View(), true, false);
        return;
    }

    // 바뀐 모듈이 없는 적용(주석만 고친 저장·같은 목록)은 알림 없이 한 줄이다(32.101절 N4).
    if (pendingReport_.modules == 0) {
        Log::Info(LogSparksSave, "The Sparks program did not change; nothing was reloaded");
        return;
    }

    StringBuilder<SparksReloadSummaryBytes> summary(allocator_);
    summary.AppendFormat("{} modules, {} class revisions, {} objects replaced, {} regenerated, {} "
                         "lost",
                         pendingReport_.modules, pendingReport_.typeRevisions,
                         pendingReport_.replacedObjects, pendingReport_.regenerated,
                         pendingReport_.regenerationLost);
    // 요약을 짓지 못하면(할당 실패) 부제 없이 알린다.
    Notify(SparksReloadedText, summary.HasFailed() ? StringView() : summary.View(), false, false);
}

void ShellSparksReload::ObserveReload(void* context, const ScriptSessionReload& result) noexcept {
    auto& self = *static_cast<ShellSparksReload*>(context);
    self.pending_ = true;
    self.pendingError_ = result.error;
    self.pendingReport_ = result.report;
    // 원인 사본을 쥐지 못하면 부제 없이 알린다(알림은 잃지 않는다 — c-D3).
    if (!self.pendingReason_.TryAssign(result.reason)) {
        self.pendingReason_.Clear();
    }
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
