#include "ShellSparksSave.h"

#include "ShellSparksMessageLog.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildRequest.h>
#include <EditorBackend/ProjectBuild/SparksTryoutPlan.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Progress/ProgressHub.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 경로의 마지막 성분이다(구분자 '/').
StringView SparksSaveLastName(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/') {
        --start;
    }

    return StringView(path.Data() + start, path.ByteCount() - start);
}

// 이름 바꾸기 외 사건의 경로 하나를 본다(b-D4).
SparksSaveMark ClassifySparksSavePath(StringView path, platform::DirectoryChangeKind kind,
                                      platform::DirectoryEntryKind entry) noexcept {
    if (path.IsEmpty()) {
        return SparksSaveMark::None;
    }

    const bool directory = entry == platform::DirectoryEntryKind::Directory;
    if (IsSparksExcludedPath(path, directory)) {
        return SparksSaveMark::None;
    }

    if (IsSparksSourceFileName(SparksSaveLastName(path))) {
        return SparksSaveMark::Change;
    }

    if (directory) {
        // 폴더 자신의 Modified는 안 항목이 바뀐 흔적이다(안 항목은 따로 온다). 만들기·지우기·
        // 이름 바꾸기·옮기기는 그 아래 원천을 옮길 수 있다(Windows는 폴더 사건 하나만 알린다).
        return kind == platform::DirectoryChangeKind::Modified ? SparksSaveMark::None
                                                               : SparksSaveMark::Change;
    }

    // 폴더인지 모른다(Windows Removed 등) — 훑어 본다.
    return entry == platform::DirectoryEntryKind::Unknown ? SparksSaveMark::Verify
                                                          : SparksSaveMark::None;
}

// 훑기 시간 로그의 단위 환산이다.
constexpr double SparksSaveMillisecondsPerSecond = 1000.0;
// 셸이 닫힐 때 취소한 compile이 끝나기를 기다리는 상한이다(32.122절 M1 — 도구가 잠금을 남기지
// 않게).
constexpr uint32 SparksSaveCloseWaitMilliseconds = 10000;
constexpr uint32 SparksSaveMillisecondsPerSecondCount = 1000;
// Output Log 진단 글의 inline 칸이다(넘으면 allocator로 자란다).
constexpr usize SparksSaveDiagnosticTextBytes = 512;

// 진행 작업 글자다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.112절 f4-D6·32.121절 c2-D2).
constexpr TextLiteral SparksCompileProgressTitle =
    Loc("Shell.Sparks.CompileProgress", "Compiling Sparks scripts");
constexpr TextLiteral SparksCompileLoadingText = Loc("Shell.Sparks.CompileLoading", "Loading");
constexpr TextLiteral SparksCompileCompilingText =
    Loc("Shell.Sparks.CompileCompiling", "Compiling");
constexpr TextLiteral SparksCompileIssuingText = Loc("Shell.Sparks.CompileIssuing", "Issuing IDs");
constexpr TextLiteral SparksCompileWritingText = Loc("Shell.Sparks.CompileWriting", "Writing");
constexpr TextLiteral SparksCompileWritingCountText =
    Loc("Shell.Sparks.CompileWritingCount", "Writing {Done}/{Total}");
constexpr TextLiteral SparksCompileErrorsText =
    Loc("Shell.Sparks.CompileErrors", "Errors: {Count}");
// 은퇴 결과 글이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.127절 d4-D4).
constexpr TextLiteral SparksRetiredOneText = Loc("Shell.Sparks.RetiredOne", "Stable ID retired");
constexpr TextLiteral SparksRetiredManyText =
    Loc("Shell.Sparks.RetiredMany", "{Count} stable IDs retired");
constexpr TextLiteral SparksRetiredCompileFailedText =
    Loc("Shell.Sparks.RetiredCompileFailed", "Stable IDs retired — compile failed");
constexpr TextLiteral SparksRetiredCompileCancelledText =
    Loc("Shell.Sparks.RetiredCompileCancelled", "Stable IDs retired — the compile was cancelled");
constexpr TextLiteral SparksNotRetiredText =
    Loc("Shell.Sparks.NotRetired", "Stable IDs not retired: {Reason}");
// 대기한 은퇴를 저장 compile이 꺼져 버릴 때의 사유다(d4 리뷰 S2).
constexpr TextLiteral SparksRetireOffText =
    Loc("Shell.Sparks.RetireDroppedOff", "Sparks compiles were turned off");
// 도구가 사유 없이 은퇴를 보고하지 않았을 때의 사유다(출력 없이 0으로 끝남 등).
constexpr TextLiteral SparksRetireUnreportedText =
    Loc("Shell.Sparks.RetireUnreported", "the compile did not report the retired IDs");

SparksSaveMark StrongerSparksSaveMark(SparksSaveMark left, SparksSaveMark right) noexcept {
    return static_cast<uint8>(left) >= static_cast<uint8>(right) ? left : right;
}

// Poll 콜백 문맥이다.
struct SparksSaveVisit {
    ShellSparksSave* self = nullptr;
    double nowSeconds = 0.0;
};

// 종료 때 끝난 은퇴 compile의 결과 이름이다(Output Log용).
StringView SparksRetireShutdownName(bool retired, ProjectRebuildState state) noexcept {
    if (!retired) {
        return state == ProjectRebuildState::Cancelled ? "not retired, the compile was cancelled"
                                                       : "not retired";
    }

    if (state == ProjectRebuildState::Succeeded) {
        return "retired";
    }

    return state == ProjectRebuildState::Cancelled ? "retired, the compile was cancelled"
                                                   : "retired, the compile failed";
}

} // namespace

ShellSparksSave::ShellSparksSave(Allocator& allocator, ProjectBuildProcess& process,
                                 ShellTryoutScripts scripts, StringView tool, StringView sdkRoot,
                                 ErrorCode toolProblem) noexcept
    : allocator_(allocator), scripts_(scripts), tool_(tool), sdkRoot_(sdkRoot),
      toolProblem_(toolProblem), compile_(process), output_(allocator), diagnostics_(allocator),
      sourceFolders_(allocator), scanFolders_(allocator), retirePending_(allocator),
      retireRunning_(allocator), retireViews_(allocator) {
}

ShellSparksSave::~ShellSparksSave() noexcept {
    closing_ = true;
    if (!retirePending_.IsEmpty()) {
        Log::Info(LogSparksSave,
                  "The pending stable ID retirement is dropped because the shell is closing");
        retirePending_.Clear();
    }

    // 도는 compile은 정상 취소로 멈추고 끝을 기다린다(32.122절 M1 — 도구를 죽이면 잠금 파일이
    // 남는다). 상한 안에 끝나지 않으면 process 소멸이 자손까지 끝낸다.
    if (compile_.State() == ProjectRebuildState::Running) {
        Log::Info(LogSparksSave, "Waiting for the Sparks compile to stop before the shell closes");
        compile_.Cancel();
        compile_.WaitToFinish(*this, SparksSaveCloseWaitMilliseconds);
        if (compile_.State() == ProjectRebuildState::Running) {
            Log::Warning(LogSparksSave,
                         "The Sparks compile did not stop within {Seconds} s and is ended; if the "
                         "next compile reports a held lock, delete the lock file it names",
                         SparksSaveCloseWaitMilliseconds / SparksSaveMillisecondsPerSecondCount);
        }
    }

    // 도는 compile의 진행 작업은 취소로 끝낸다(handle 소멸의 Abandoned Warning을 겹쳐 남기지
    // 않는다).
    if (task_.IsValid()) {
        (void)task_.Finish(ProgressOutcome::Cancelled);
    }

    watcher_.Close();
}

Result<void> ShellSparksSave::Start(SparksSaveMode mode) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    started_ = true;
    mode_ = mode;
    if (mode == SparksSaveMode::Off) {
        return Result<void>::Success();
    }

    if (scripts_.projectDirectory.IsEmpty() || scripts_.projectName.IsEmpty() ||
        scripts_.configuration.IsEmpty()) {
        offReason_ = SparksSaveOffReason::NoProject;
        return Result<void>::Success();
    }

    if (tool_.IsEmpty()) {
        offReason_ = SparksSaveOffReason::NoTool;
        Log::Info(LogSparksSave,
                  "Sparks scripts are not compiled on save: no SDK build tool was found ({Error})",
                  ErrorCodeName(toolProblem_));
        return Result<void>::Success();
    }

    enabled_ = true;
    offReason_ = SparksSaveOffReason::None;
    // 감시를 먼저 연다(기준 훑기와 감시 사이의 바뀜을 놓치지 않게).
    if (mode == SparksSaveMode::Watched) {
        if (const platform::FileStatus opened = watcher_.Open(
                scripts_.projectDirectory.Data(), scripts_.projectDirectory.ByteCount());
            !opened) {
            Log::Warning(LogSparksSave,
                         "Sparks sources under {Directory} are not watched ({Error}); save compile "
                         "is off",
                         scripts_.projectDirectory, ErrorCodeName(FileErrorCode(opened)));
            Disable(SparksSaveOffReason::NotWatched);
            return Result<void>::Success();
        }
    }

    if (auto scanned = ScanSources(baseline_); !scanned) {
        Log::Warning(LogSparksSave,
                     "The Sparks sources under {Directory} could not be scanned "
                     "({Error}); the next change compiles them",
                     scripts_.projectDirectory, ErrorCodeName(scanned.Error()));
        return Result<void>::Success();
    }

    baselineValid_ = true;
    // Strata를 닫은 동안 바뀐 원천이면 첫 Tick 뒤 compile한다(b-D2 — Play를 기다리지 않는다).
    StringBuilder<TryoutProgramFileBytes> programFile(allocator_);
    SparksTryoutStep failed = SparksTryoutStep::Scan;
    auto plan = PlanSparksTryout(platform::PhysicalFileSystem(), scripts_.projectDirectory,
                                 scripts_.projectName, scripts_.configuration, &baseline_,
                                 programFile, failed);
    if (!plan) {
        // 목록을 읽지 못했다 — 첫 Tick 뒤 compile이 다시 쓴다(원인은 compile이 다시 알린다).
        Log::Warning(LogSparksSave,
                     "The Sparks program state of {Directory} could not be read ({Error}); the "
                     "sources are compiled",
                     scripts_.projectDirectory, ErrorCodeName(plan.Error()));
        startupMark_ = true;
    } else if (plan.Value() == SparksTryoutState::NoProgram ||
               plan.Value() == SparksTryoutState::Stale) {
        startupMark_ = true;
    }

    return Result<void>::Success();
}

SparksSaveMark ShellSparksSave::NoteChange(const platform::DirectoryChange& change,
                                           double nowSeconds) noexcept {
    if (!enabled_) {
        return SparksSaveMark::None;
    }

    const StringView path(change.path, change.pathBytes);
    SparksSaveMark mark = SparksSaveMark::None;
    switch (change.kind) {
    case platform::DirectoryChangeKind::Overflow:
        mark = !path.IsEmpty() && IsSparksExcludedPath(path, true) ? SparksSaveMark::None
                                                                   : SparksSaveMark::Verify;
        break;
    case platform::DirectoryChangeKind::RootRemoved:
        Log::Warning(LogSparksSave,
                     "The project folder {Directory} was removed; save compile is off",
                     scripts_.projectDirectory);
        Disable(SparksSaveOffReason::FolderRemoved);
        return SparksSaveMark::None;
    default:
        mark = StrongerSparksSaveMark(
            ClassifySparksSavePath(path, change.kind, change.entry),
            ClassifySparksSavePath(StringView(change.oldPath, change.oldPathBytes), change.kind,
                                   change.entry));
        // 폴더인지 모르는 지우기는 원천 폴더(또는 그 조상)일 때만 훑는다(c-D8 — 다른 파일을 지울
        // 때마다 프로젝트를 훑지 않는다).
        if (mark == SparksSaveMark::Verify &&
            change.kind == platform::DirectoryChangeKind::Removed && !MayHoldSources(path)) {
            mark = SparksSaveMark::None;
        }

        break;
    }

    Mark(mark, nowSeconds);
    return mark;
}

void ShellSparksSave::Mark(SparksSaveMark mark, double nowSeconds) noexcept {
    if (!enabled_ || mark == SparksSaveMark::None) {
        return;
    }

    mark_ = StrongerSparksSaveMark(mark_, mark);
    markedAt_ = nowSeconds;
    // 새 변경 표시(저장 사건·명령)는 사용자 취소의 멈춤을 푼다(c2-D3). 확인 표시(감시 넘침·Poll
    // 실패·종류 모르는 지우기)는 풀지 않는다(32.122절 S1).
    if (mark == SparksSaveMark::Change) {
        suspended_ = false;
    }
}

void ShellSparksSave::Tick(double nowSeconds) noexcept {
    lastNow_ = nowSeconds;
    // 진행 작업의 Cancel이다(c2-D3 — HoldForRebuild와 같은 취소). 원천은 compile되지 않았으므로
    // 변경 표시를 남기고, 새 표시나 CompileNow까지 자동 compile을 멈춘다.
    if (task_.IsValid() && !cancelHandled_ && compile_.State() == ProjectRebuildState::Running &&
        task_.Token().IsCancellationRequested()) {
        cancelHandled_ = true;
        Log::Info(LogSparksSave, "The Sparks compile was cancelled");
        compile_.Cancel();
        Mark(SparksSaveMark::Change, nowSeconds);
        suspended_ = true;
    }

    // 취소한 compile도 끝까지 거둔다(꺼진 뒤에도 — 자식 종료를 본다).
    if (compile_.State() == ProjectRebuildState::Running) {
        compile_.Pump(*this);
    }

    if (!enabled_) {
        watcher_.Close();
        return;
    }

    if (watcher_.IsOpen()) {
        PollWatch(nowSeconds);
        if (!enabled_) {
            watcher_.Close();
            return;
        }
    }

    if (startupMark_) {
        startupMark_ = false;
        Mark(SparksSaveMark::Change, nowSeconds);
    }

    if (held_ || suspended_ || !IsToolIdle() || mark_ == SparksSaveMark::None ||
        nowSeconds - markedAt_ < SparksSaveQuietSeconds) {
        return;
    }

    Settle();
}

void ShellSparksSave::CompileNow() noexcept {
    if (!enabled_) {
        return;
    }

    // Play·명령은 사용자 취소의 멈춤을 푼다(c2-D3 — 남은 표시는 지금이나 끝난 뒤 돈다).
    suspended_ = false;
    if (held_ || !IsToolIdle()) {
        return;
    }

    if (startupMark_) {
        startupMark_ = false;
        Mark(SparksSaveMark::Change, lastNow_);
    }

    if (mark_ != SparksSaveMark::None) {
        Settle();
    }
}

void ShellSparksSave::CompileScripts() noexcept {
    if (!enabled_) {
        return;
    }

    Mark(SparksSaveMark::Change, lastNow_);
    CompileNow();
}

void ShellSparksSave::HoldForRebuild() noexcept {
    held_ = true;
    if (compile_.State() == ProjectRebuildState::Running) {
        // 다시 빌드가 Sparks 단계 앞에서 실패할 수 있다 — 놓은 뒤 한 번 더 돈다(b-D7).
        Log::Info(LogSparksSave, "The Sparks compile is cancelled for the project rebuild");
        compile_.Cancel();
        Mark(SparksSaveMark::Change, lastNow_);
    }
}

void ShellSparksSave::ReleaseRebuild() noexcept {
    held_ = false;
}

void ShellSparksSave::OnOutputLine(StringView line, bool truncated) noexcept {
    // 구조 모드라 ProjectRebuild는 줄을 로그에 쓰지 않는다(32.119절 c1-D2) — 여기서 사건별로
    // 남긴다.
    if (truncated) {
        Log::Error(LogSparksSave, "A Sparks compile output line was cut at {Bytes} bytes: {Line}",
                   line.ByteCount(), line);
        diagnostics_.MarkIncomplete();
        return;
    }

    const uint32 outOfMemoryBefore = output_.OutOfMemoryCount();
    switch (output_.Parse(line)) {
    case SparksCompileLineKind::Diagnostic:
        HandleDiagnosticLine();
        break;
    case SparksCompileLineKind::Progress:
        SetProgressStage(output_.Progress());
        break;
    case SparksCompileLineKind::Result:
        // 판정은 끝에 파서 요약으로 한다.
        break;
    case SparksCompileLineKind::Log: {
        const SparksCompileLogView& event = output_.LogEvent();
        switch (event.level) {
        case SparksCompileLogLevel::Info:
            Log::Info(LogSparksSave, "{Message}", event.message);
            break;
        case SparksCompileLogLevel::Warning:
            Log::Warning(LogSparksSave, "{Message}", event.message);
            break;
        case SparksCompileLogLevel::Error:
            Log::Error(LogSparksSave, "{Message}", event.message);
            break;
        }

        break;
    }
    case SparksCompileLineKind::Unparsed:
        HandleUnparsedLine(line, outOfMemoryBefore);
        break;
    }
}

void ShellSparksSave::HandleDiagnosticLine() noexcept {
    const SparksCompileDiagnosticView& diagnostic = output_.Diagnostic();
    ++diagnosticLines_;
    if (auto added = diagnostics_.Add(diagnostic); !added) {
        Log::Error(LogSparksSave, "A Sparks diagnostic could not be kept ({Error})",
                   ErrorCodeName(added.Error()));
    }

    StringBuilder<SparksSaveDiagnosticTextBytes> text(allocator_);
    if (auto written = AppendSparksDiagnosticText(text, diagnostic); !written) {
        Log::Error(LogSparksSave,
                   "A Sparks diagnostic {Code} could not be written to the log ({Error})",
                   diagnostic.code, ErrorCodeName(written.Error()));
        return;
    }

    Log::Error(LogSparksSave, "{Diagnostic}", text.View());
}

void ShellSparksSave::HandleUnparsedLine(StringView line, uint32 outOfMemoryBefore) noexcept {
    // 취소한 compile의 글 줄(러너의 `ROCKS-BUILD-CANCELLED` 등)은 오류가 아니다. 목록은 버리므로
    // incomplete 표시도 하지 않는다(32.122절 M1).
    if (compile_.CancelRequested()) {
        Log::Info(LogSparksSave, "Output of the cancelled Sparks compile: {Line}", line);
        return;
    }

    if (output_.OutOfMemoryCount() != outOfMemoryBefore) {
        Log::Error(LogSparksSave,
                   "A Sparks compile output line could not be read ({Error}): {Line}",
                   ErrorCodeName(ErrorCode::OutOfMemory), line);
    } else {
        Log::Error(LogSparksSave, "Unreadable Sparks compile output: {Line}", line);
    }

    diagnostics_.MarkIncomplete();
}

void ShellSparksSave::OnFinished(const ProjectRebuild& rebuild) noexcept {
    ++compileCount_;
    lastResult_ = rebuild.State();
    const bool cancelled = lastResult_ == ProjectRebuildState::Cancelled;
    const bool succeeded = lastResult_ == ProjectRebuildState::Succeeded;
    if (!cancelled && output_.SawBuildResult() && output_.BuildDiagnostics() != diagnosticLines_) {
        Log::Warning(LogSparksSave,
                     "The Sparks compile reported {Reported} diagnostics but {Received} arrived; "
                     "the diagnostic list is incomplete",
                     output_.BuildDiagnostics(), diagnosticLines_);
        diagnostics_.MarkIncomplete();
    }

    RetireResult retire = RetireResult::None;
    if (!retireRunning_.IsEmpty()) {
        retire = output_.RetireSucceeded(retireRunning_.Size()) ? RetireResult::Retired
                                                                : RetireResult::NotRetired;
    }

    // 취소했거나 build result 없이 실패한 끝(인자 오류·러너 예외·도구 충돌)은 앞 목록을 둔다.
    // 성공했는데 result가 없으면(패키지 없음 — 도구를 돌지 않았다) 빈 목록을 확정한다(32.121절 N1).
    // 은퇴하지 못한 compile은 성공으로 끝나도 실패라 앞 목록을 둔다(d4 리뷰 S1).
    const bool failedEnd = !succeeded || retire == RetireResult::NotRetired;
    if (cancelled || (!output_.SawBuildResult() && failedEnd)) {
        diagnostics_.Abandon();
        lastCommitted_ = false;
    } else {
        diagnostics_.Commit();
        lastCommitted_ = true;
    }

    const bool tracked = task_.IsValid();
    FinishProgress(rebuild, retire);
    NotifyRetire(rebuild, retire, tracked);
    retireViews_.Clear();
    retireRunning_.Clear();
}

void ShellSparksSave::BeginProgress() noexcept {
    lastTaskId_ = NoProgressTask;
    const Text title(SparksCompileProgressTitle);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Background;
    desc.cancel = ProgressCancel::UserCancellable;
    auto begun = ProgressHub::Get().Begin(desc);
    if (!begun) {
        // hub를 켜지 않은 호스트(시험·도구)는 정상 구성이다.
        if (begun.Error() == ErrorCode::NotReady) {
            Log::Debug(LogSparksSave, "The progress hub is off; the Sparks compile runs without "
                                      "progress");
        } else if (!progressWarned_) {
            progressWarned_ = true;
            Log::Warning(LogSparksSave,
                         "The Sparks compile progress could not start ({Error}); compiles run "
                         "without progress",
                         ErrorCodeName(begun.Error()));
        }

        return;
    }

    task_ = Move(begun.Value());
    lastTaskId_ = task_.Id();
}

void ShellSparksSave::SetProgressStage(const SparksCompileProgress& progress) noexcept {
    if (!task_.IsValid()) {
        return;
    }

    Text message;
    switch (progress.stage) {
    case SparksCompileStage::Load:
        message = Text(SparksCompileLoadingText);
        break;
    case SparksCompileStage::Compile:
        message = Text(SparksCompileCompilingText);
        break;
    case SparksCompileStage::Issue:
        message = Text(SparksCompileIssuingText);
        break;
    case SparksCompileStage::Write:
        message = progress.total == 0
                      ? Text(SparksCompileWritingText)
                      : Text::Format(SparksCompileWritingCountText,
                                     {{"Done", progress.done}, {"Total", progress.total}});
        break;
    }

    if (auto set = task_.SetMessage(message); !set) {
        Log::Warning(LogSparksSave,
                     "The Sparks compile progress message could not change ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void ShellSparksSave::FinishProgress(const ProjectRebuild& rebuild, RetireResult retire) noexcept {
    if (!task_.IsValid()) {
        return;
    }

    // 은퇴하지 못한 compile은 도구가 성공으로 끝나도 실패다(d4-D4 — 요청한 일을 하지 못했다).
    const ProjectRebuildState state = rebuild.State();
    Result<void> finished = Result<void>::Success();
    if (state == ProjectRebuildState::Cancelled) {
        finished = task_.Finish(ProgressOutcome::Cancelled);
    } else if (state == ProjectRebuildState::Succeeded && retire != RetireResult::NotRetired) {
        finished = task_.Finish(ProgressOutcome::Succeeded);
    } else {
        finished = task_.Finish(ProgressOutcome::Failed, FailureDetail(rebuild, retire));
    }

    if (!finished) {
        Log::Warning(LogSparksSave, "The Sparks compile progress could not finish ({Error})",
                     ErrorCodeName(finished.Error()));
    }

    task_ = ProgressTaskHandle();
}

Text ShellSparksSave::FailureDetail(const ProjectRebuild& rebuild,
                                    RetireResult retire) const noexcept {
    if (retire == RetireResult::Retired) {
        return Text(SparksRetiredCompileFailedText);
    }

    // 사유: build result의 진단 수, 마지막 error log, 마지막 해석하지 못한 줄, 실행 실패 글 순.
    const StringView cause = !output_.LastErrorLog().IsEmpty()  ? output_.LastErrorLog()
                             : !output_.LastProblem().IsEmpty() ? output_.LastProblem()
                                                                : rebuild.FailureText();
    if (retire == RetireResult::NotRetired) {
        return Text::Format(SparksNotRetiredText,
                            {{"Reason", cause.IsEmpty() ? Text(SparksRetireUnreportedText)
                                                        : Text::FromValue(cause)}});
    }

    return output_.SawBuildResult() && output_.BuildDiagnostics() > 0
               ? Text::Format(SparksCompileErrorsText, {{"Count", output_.BuildDiagnostics()}})
               : Text::FromValue(cause);
}

void ShellSparksSave::NotifyRetire(const ProjectRebuild& rebuild, RetireResult retire,
                                   bool tracked) noexcept {
    const ProjectRebuildState state = rebuild.State();
    if (retire == RetireResult::None) {
        return;
    }

    // 종료 중에는 알림 서비스가 먼저 풀린다(결과만 남긴다 — d4 리뷰 N1).
    if (closing_ && notifications_ == nullptr) {
        Log::Info(LogSparksSave, "The stable ID retirement ended at shutdown: {Result}",
                  SparksRetireShutdownName(retire == RetireResult::Retired, state));
        return;
    }

    if (retire == RetireResult::Retired && state == ProjectRebuildState::Succeeded) {
        const usize count = retireRunning_.Size();
        PostRetireNotice(count == 1 ? Text(SparksRetiredOneText)
                                    : Text::Format(SparksRetiredManyText,
                                                   {{"Count", static_cast<uint32>(count)}}),
                         Text(), false, false);
        return;
    }

    if (state == ProjectRebuildState::Cancelled) {
        if (retire == RetireResult::Retired) {
            PostRetireNotice(Text(SparksRetiredCompileCancelledText), Text(), false, false);
        } else {
            Log::Info(LogSparksSave,
                      "The stable ID retirement was cancelled before it was written");
        }

        return;
    }

    // 실패는 진행 실패 알림 하나다(d3-D3 링크 규칙). 진행 작업이 없을 때만 직접 알린다.
    if (!tracked) {
        PostRetireNotice(Text(SparksCompileProgressTitle), FailureDetail(rebuild, retire), true,
                         lastCommitted_ && !diagnostics_.Diagnostics().IsEmpty());
    }
}

void ShellSparksSave::PostRetireNotice(Text&& text, Text&& detail, bool failed,
                                       bool messageLog) noexcept {
    if (notifications_ == nullptr) {
        if (!noticeWarned_) {
            noticeWarned_ = true;
            Log::Warning(LogSparksSave, "The stable ID retirement result has no notification "
                                        "service; see the Output Log");
        }

        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.subText = Move(detail);
    if (failed) {
        info.defaultState = ui::NotificationCompletionState::Fail;
        // 진단 목록이 있는 실패는 Message Log를, 그 밖은 Output Log를 연다(링크는 하나 — d3-D3).
        if (!messageLog || !notifications_->AddShowMessageLogLink(info, SparksMessageLogId)) {
            (void)notifications_->AddShowLogLink(info);
        }
    } else {
        info.defaultState = ui::NotificationCompletionState::Success;
    }

    // 원인은 Add가 Warning으로 남긴다(STD93).
    (void)notifications_->Add(Move(info));
}

Result<void> ShellSparksSave::RequestRetire(Span<const StringView> entries) noexcept {
    if (!enabled_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsRetiring()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (entries.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entries.Size() > MaxRetireIdsPerCompile) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const StringView entry : entries) {
        if (entry.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (entry.ByteCount() > MaxRetireIdBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    for (const StringView entry : entries) {
        String copy(allocator_);
        auto kept = copy.TryAssign(entry);
        if (kept) {
            kept = retirePending_.TryPushBack(Move(copy));
        }

        if (!kept) {
            retirePending_.Clear();
            return kept;
        }
    }

    Log::Info(LogSparksSave, "Retiring {Count} stable IDs with the next Sparks compile",
              entries.Size());
    // 명령과 같다(c2-D3): 변경 표시가 멈춤을 풀고, 쉬고 있으면 지금 돈다.
    Mark(SparksSaveMark::Change, lastNow_);
    CompileNow();
    return Result<void>::Success();
}

void ShellSparksSave::PollWatch(double nowSeconds) noexcept {
    SparksSaveVisit visit{.self = this, .nowSeconds = nowSeconds};
    const platform::FileStatus polled = watcher_.Poll(
        [](const platform::DirectoryChange& change, void* context) noexcept {
            auto& state = *static_cast<SparksSaveVisit*>(context);
            (void)state.self->NoteChange(change, state.nowSeconds);
            return true;
        },
        &visit);
    if (polled) {
        pollFailureNoted_ = false;
        return;
    }

    // 감시는 열린 채 다음 Poll이 Overflow부터 보낸다(DirectoryWatcher 계약).
    if (!pollFailureNoted_) {
        pollFailureNoted_ = true;
        Log::Warning(LogSparksSave,
                     "Sparks sources under {Directory} could not be polled ({Error}); they are "
                     "scanned instead",
                     scripts_.projectDirectory, ErrorCodeName(FileErrorCode(polled)));
    }

    Mark(SparksSaveMark::Verify, nowSeconds);
}

Result<void> ShellSparksSave::ScanSources(SparksSourceScan& out) noexcept {
    scanFolders_.Clear();
    scanFoldersFailed_ = false;
    auto scanned = ScanSparksSources(platform::PhysicalFileSystem(), scripts_.projectDirectory, out,
                                     &ShellSparksSave::NoteSourceFolder, this);
    if (!scanned) {
        scanFolders_.Clear();
        return scanned;
    }

    sourceFolders_ = Move(scanFolders_);
    foldersKnown_ = !scanFoldersFailed_;
    if (scanFoldersFailed_) {
        Log::Warning(LogSparksSave,
                     "The Sparks source folders could not be recorded ({Error}); every removal is "
                     "scanned",
                     ErrorCodeName(ErrorCode::OutOfMemory));
    }

    return scanned;
}

void ShellSparksSave::NoteSourceFolder(StringView relativeFolder, void* context) noexcept {
    auto& self = *static_cast<ShellSparksSave*>(context);
    if (self.scanFoldersFailed_) {
        return;
    }

    String folder(self.allocator_);
    if (!folder.TryAssign(relativeFolder) || !self.scanFolders_.TryPushBack(Move(folder))) {
        self.scanFoldersFailed_ = true;
    }
}

bool ShellSparksSave::MayHoldSources(StringView relative) const noexcept {
    if (!baselineValid_ || !foldersKnown_) {
        return true;
    }

    // Windows 경로는 대소문자를 가리지 않는다(넓게 보면 훑기 한 번이다).
    for (const String& folder : sourceFolders_) {
        const StringView known = folder.View();
        if (known.StartsWith(relative, StringComparison::IgnoreAsciiCase) &&
            (known.ByteCount() == relative.ByteCount() ||
             known.Data()[relative.ByteCount()] == '/')) {
            return true;
        }
    }

    return false;
}

void ShellSparksSave::Settle() noexcept {
    const SparksSaveMark mark = mark_;
    mark_ = SparksSaveMark::None;
    SparksSourceScan scan;
    const uint64 scanStart = platform::MonotonicTicks();
    auto scanned = ScanSources(scan);
    Log::Debug(LogSparksSave,
               "The Sparks sources were scanned in {Milliseconds} ms ({Sources} files)",
               static_cast<double>(platform::MonotonicTicks() - scanStart) *
                   SparksSaveMillisecondsPerSecond /
                   static_cast<double>(platform::MonotonicTickFrequency()),
               scan.packages + scan.sources);
    if (mark == SparksSaveMark::Verify && scanned && baselineValid_ &&
        scan.SameSources(baseline_)) {
        return;
    }

    if (scanned) {
        baseline_ = scan;
        baselineValid_ = true;
    } else {
        // 원인은 도구가 다시 알린다. 다음 확인은 언제나 compile한다.
        Log::Warning(LogSparksSave,
                     "The Sparks sources under {Directory} could not be scanned ({Error}); "
                     "compiling them anyway",
                     scripts_.projectDirectory, ErrorCodeName(scanned.Error()));
        baselineValid_ = false;
    }

    StartCompile();
}

void ShellSparksSave::StartCompile() noexcept {
    // 대기한 은퇴는 이 compile이 가져간다(d4-D3). 칸은 항목 수만큼 미리 잡아 두었다.
    retireViews_.Clear();
    retireRunning_ = Move(retirePending_);
    retirePending_ = Array<String>(allocator_);
    if (auto reserved = retireViews_.TryReserve(retireRunning_.Size()); !reserved) {
        Log::Warning(LogSparksSave, "The stable IDs could not be prepared for retiring ({Error})",
                     ErrorCodeName(reserved.Error()));
        // 이 compile은 보통 compile로 돈다. 사용자가 확인한 은퇴는 실패로 알린다(d4 리뷰 S2).
        PostRetireNotice(
            Text(SparksCompileProgressTitle),
            Text::Format(
                SparksNotRetiredText,
                {{"Reason", Text::FromValue(StringView(ErrorCodeName(reserved.Error())))}}),
            true, false);
        retireRunning_.Clear();
    }

    for (const String& entry : retireRunning_) {
        (void)retireViews_.TryPushBack(entry.View());
    }

    const ProjectRebuildRequest request{.tool = tool_,
                                        .sdkRoot = sdkRoot_,
                                        .projectDirectory = scripts_.projectDirectory,
                                        .projectName = scripts_.projectName,
                                        .configuration = scripts_.configuration,
                                        .command = ProjectToolCommand::Sparks,
                                        .log = &LogSparksSave,
                                        .structuredOutput = true,
                                        .retireIds = retireViews_.View()};
    if (auto started = compile_.Start(request); !started) {
        // 도구를 시작하지 못한 까닭(Failed)은 ProjectRebuild가 남겼다. 입력이 칸을 넘는 등 그 앞의
        // 거부는 여기서 남긴다. 다음 저장이 다시 돈다.
        const ErrorCode error = started.Error();
        // 도구가 도는 동안은 시작하지 않는다(Tick·CompileNow가 IsToolIdle을 본다).
        if (error == ErrorCode::Busy) {
            platform::Fatal("The Sparks save compile started while the tool was running");
        }

        if (error == ErrorCode::InvalidArgument || error == ErrorCode::CapacityExceeded) {
            Log::Warning(LogSparksSave, "The Sparks compile could not start ({Error})",
                         ErrorCodeName(started.Error()));
        }

        ++compileCount_;
        lastResult_ = ProjectRebuildState::Failed;
        lastCommitted_ = false;
        // 시작하지 못한 은퇴는 버리고 알린다(진행 작업이 없다 — d4-D3).
        if (!retireRunning_.IsEmpty()) {
            PostRetireNotice(
                Text(SparksCompileProgressTitle),
                Text::Format(SparksNotRetiredText,
                             {{"Reason", Text::FromValue(StringView(ErrorCodeName(error)))}}),
                true, false);
            retireViews_.Clear();
            retireRunning_.Clear();
        }

        return;
    }

    output_.BeginCompile();
    diagnostics_.BeginCompile();
    lastCommitted_ = false;
    diagnosticLines_ = 0;
    cancelHandled_ = false;
    BeginProgress();
}

void ShellSparksSave::Disable(SparksSaveOffReason reason) noexcept {
    if (!retirePending_.IsEmpty()) {
        Log::Warning(LogSparksSave,
                     "The pending stable ID retirement is dropped because Sparks compiles are off");
        retirePending_.Clear();
        // 사용자가 확인한 은퇴가 조용히 사라지지 않게 실패로 알린다(d4 리뷰 S2).
        PostRetireNotice(
            Text(SparksCompileProgressTitle),
            Text::Format(SparksNotRetiredText, {{"Reason", Text(SparksRetireOffText)}}), true,
            false);
    }

    enabled_ = false;
    offReason_ = reason;
    suspended_ = false;
    mark_ = SparksSaveMark::None;
    startupMark_ = false;
}

} // namespace rocks::editor
