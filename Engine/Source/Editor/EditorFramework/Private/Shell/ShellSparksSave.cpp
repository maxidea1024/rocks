#include "ShellSparksSave.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildRequest.h>
#include <EditorBackend/ProjectBuild/SparksTryoutPlan.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>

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

SparksSaveMark StrongerSparksSaveMark(SparksSaveMark left, SparksSaveMark right) noexcept {
    return static_cast<uint8>(left) >= static_cast<uint8>(right) ? left : right;
}

// Poll 콜백 문맥이다.
struct SparksSaveVisit {
    ShellSparksSave* self = nullptr;
    double nowSeconds = 0.0;
};

} // namespace

ShellSparksSave::ShellSparksSave(Allocator& allocator, ProjectBuildProcess& process,
                                 ShellTryoutScripts scripts, StringView tool, StringView sdkRoot,
                                 ErrorCode toolProblem) noexcept
    : allocator_(allocator), scripts_(scripts), tool_(tool), sdkRoot_(sdkRoot),
      toolProblem_(toolProblem), compile_(process), sourceFolders_(allocator),
      scanFolders_(allocator) {
}

ShellSparksSave::~ShellSparksSave() noexcept {
    // 자식은 process 소멸이 끝낸다(자손 포함 — PlatformProjectBuildProcess).
    if (compile_.State() == ProjectRebuildState::Running) {
        Log::Warning(LogSparksSave, "The Sparks compile is stopped because the shell closes");
    }

    watcher_.Close();
}

Result<void> ShellSparksSave::Start(SparksSaveMode mode) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    started_ = true;
    mode_ = mode;
    if (mode == SparksSaveMode::Off || scripts_.projectDirectory.IsEmpty() ||
        scripts_.projectName.IsEmpty() || scripts_.configuration.IsEmpty()) {
        return Result<void>::Success();
    }

    if (tool_.IsEmpty()) {
        Log::Info(LogSparksSave,
                  "Sparks scripts are not compiled on save: no SDK build tool was found ({Error})",
                  ErrorCodeName(toolProblem_));
        return Result<void>::Success();
    }

    enabled_ = true;
    // 감시를 먼저 연다(기준 훑기와 감시 사이의 바뀜을 놓치지 않게).
    if (mode == SparksSaveMode::Watched) {
        if (const platform::FileStatus opened = watcher_.Open(
                scripts_.projectDirectory.Data(), scripts_.projectDirectory.ByteCount());
            !opened) {
            Log::Warning(LogSparksSave,
                         "Sparks sources under {Directory} are not watched ({Error}); save compile "
                         "is off",
                         scripts_.projectDirectory, ErrorCodeName(FileErrorCode(opened)));
            enabled_ = false;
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
        Disable();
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
}

void ShellSparksSave::Tick(double nowSeconds) noexcept {
    lastNow_ = nowSeconds;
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

    if (held_ || !IsToolIdle() || mark_ == SparksSaveMark::None ||
        nowSeconds - markedAt_ < SparksSaveQuietSeconds) {
        return;
    }

    Settle();
}

void ShellSparksSave::CompileNow() noexcept {
    if (!enabled_ || held_ || !IsToolIdle()) {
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

void ShellSparksSave::OnOutputLine(StringView, bool) noexcept {
    // 줄은 ProjectRebuild가 LogSparksSave로 Output Log에 보낸다.
}

void ShellSparksSave::OnFinished(const ProjectRebuild& rebuild) noexcept {
    ++compileCount_;
    lastResult_ = rebuild.State();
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
    const ProjectRebuildRequest request{.tool = tool_,
                                        .sdkRoot = sdkRoot_,
                                        .projectDirectory = scripts_.projectDirectory,
                                        .projectName = scripts_.projectName,
                                        .configuration = scripts_.configuration,
                                        .command = ProjectToolCommand::Sparks,
                                        .log = &LogSparksSave};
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
    }
}

void ShellSparksSave::Disable() noexcept {
    enabled_ = false;
    mark_ = SparksSaveMark::None;
    startupMark_ = false;
}

} // namespace rocks::editor
