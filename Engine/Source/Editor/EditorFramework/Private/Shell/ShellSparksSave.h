#pragma once

#include "ShellTryoutSparks.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildListener.h>
#include <EditorBackend/ProjectBuild/SparksCompileOutput.h>
#include <EditorBackend/ProjectBuild/SparksDiagnosticList.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Localization/Text.h>
#include <Platform/DirectoryWatch.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks::editor {

class EditorNotifications;
class ProjectBuildProcess;

// 마지막 원천 표시 뒤 저장 compile을 시작하기까지 기다리는 시간(초)이다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.93절 f-D3 — 저장 한 번이 여러 사건으로 오고, 여러 파일 저장이 잇달아 온다).
inline constexpr double SparksSaveQuietSeconds = 0.25;

// 저장 감시를 어떻게 여는지다(32.97절 b-D2).
enum class SparksSaveMode : uint8 {
    // 저장 compile을 하지 않는다(사람 없는 실행 — 결정적 검사).
    Off,
    // 감시는 열지 않고 표시(NoteChange·Mark)만 받는다(시험).
    Manual,
    // 프로젝트 폴더를 감시한다(편집기).
    Watched,
};

// 감시 사건 하나가 낳는 표시다(32.97절 b-D4). 셋은 세기 순서다(큰 쪽이 이긴다).
enum class SparksSaveMark : uint8 {
    // 상관없다.
    None,
    // 원천이 바뀌었을 수 있다 — 조용한 시간 뒤 훑어 기준과 다를 때만 compile한다.
    Verify,
    // 원천이 바뀌었다 — 조용한 시간 뒤 compile한다.
    Change,
};

// 저장 compile이 꺼진 까닭이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D4 — 명령
// 항목의 툴팁).
enum class SparksSaveOffReason : uint8 {
    // 켜졌다.
    None,
    // Start 전이거나 Off로 시작했다(사람 없는 실행).
    Off,
    // 프로젝트 재료(폴더·이름·구성)가 없다(임시 프로젝트·엔진 전용).
    NoProject,
    // SDK 빌드 도구를 찾지 못했다.
    NoTool,
    // 프로젝트 폴더 감시를 열지 못했다.
    NotWatched,
    // 프로젝트 폴더가 지워졌다(RootRemoved).
    FolderRemoved,
};

// Sparks 저장 compile이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2·f-D3, 32.97절
// EI6f2b — UE가 Blueprint 저장·PIE 전에 컴파일하는 자리). 프로젝트 폴더를 감시해 `.spark`·
// `SparksPackage.json5`가 바뀌면 조용한 시간 뒤 SDK 빌드 도구의 `sparks` 명령(Editor 타깃 —
// ProjectRebuild, 로그 범주 LogSparksSave)을 돌린다. 한 번에 도구 하나다: compile 중 표시는 끝난 뒤
// 다시 돌고, 다시 빌드 창이 붙잡으면(HoldForRebuild) 돌던 compile을 취소하고 놓을 때까지 기다린다.
// 도구는 늘 구조 출력이다(36-EI6f4.ko.md 32.121절 c2-D1): 진단은 Diagnostics 목록과 Output Log
// (`path:line:col: error CODE: message`)로, 러너 줄은 그 수준으로 간다. compile 하나가 진행 작업
// 하나(`Compiling Sparks scripts` — Background, 사용자 취소 가능, c2-D2)이고, 사용자가 취소하면
// 변경 표시를 남긴 채 새 표시나 CompileNow까지 자동 compile을 멈춘다(c2-D3).
//
// 사용 예(셸):
//   PlatformProjectBuildProcess process;
//   ShellSparksSave save(allocator, process, scripts, tool.Tool(), tool.SdkRoot());
//   (void)save.Start(headless ? SparksSaveMode::Off : SparksSaveMode::Watched);
//   ... 프레임마다 save.Tick(seconds);
//
// 수명: process·scripts 문자열·tool 문자열은 이 객체보다 오래 산다. UI 스레드 전용이다(감시기·
// 도구 process — 어느 호출도 기다리지 않는다).
class ShellSparksSave final : private ProjectRebuildListener {
public:
    // scripts가 하나라도 비면(임시 프로젝트·엔진 전용) 꺼짐이다. tool이 비면 Start가 Info 한 줄 뒤
    // 꺼짐이다(SDK 밖에서 빌드한 Strata — toolProblem은 그 원인).
    ShellSparksSave(Allocator& allocator, ProjectBuildProcess& process, ShellTryoutScripts scripts,
                    StringView tool, StringView sdkRoot,
                    ErrorCode toolProblem = ErrorCode::None) noexcept;
    ~ShellSparksSave() noexcept override;

    ShellSparksSave(const ShellSparksSave&) = delete;
    ShellSparksSave& operator=(const ShellSparksSave&) = delete;

    // 원천을 훑어 기준을 잡고(b-D2), Watched면 감시를 연다(못 열면 Warning 뒤 꺼짐). 시작 판정이
    // NoProgram·Stale이면 첫 Tick이 변경 표시를 한다(Manual·Watched). 오류: 두 번 부르면
    // AlreadyExists. 훑기 실패는 Warning이고 기준이 무효인 채 계속한다.
    Result<void> Start(SparksSaveMode mode) noexcept;

    // 감시 사건 하나를 받는다(Poll 콜백과 시험). 규칙은 32.97절 b-D4다. RootRemoved는 Warning 뒤
    // 꺼짐이다(감시기는 다음 Tick이 닫는다). 낳은 표시를 돌려준다(꺼졌으면 None).
    SparksSaveMark NoteChange(const platform::DirectoryChange& change, double nowSeconds) noexcept;

    // 표시를 더한다(nowSeconds는 Tick과 같은 단조 초 — 마지막 표시 시각이 된다).
    void Mark(SparksSaveMark mark, double nowSeconds) noexcept;

    // 프레임 한 번이다: 감시 사건을 받고, 도는 compile의 출력을 당기고, 마지막 표시 뒤 조용한
    // 시간이 지났고 compile이 돌지 않고 붙잡히지 않았으면 판정(b-D5)대로 compile을 시작한다.
    void Tick(double nowSeconds) noexcept;

    // Play 대기다(32.98절 c-D5): 조용한 시간을 기다리지 않고 지금 판정(b-D5)한다 — 표시가 있으면
    // 훑어 compile을 시작하고, 확인만이고 기준과 같으면 표시를 지운다. 꺼졌거나 붙잡혔거나 compile
    // 중이면 할 일이 없다(끝나면 다음 Tick·CompileNow가 남은 표시를 본다).
    void CompileNow() noexcept;

    // 수동 compile이다(Compile Sparks Scripts 명령 — 32.121절 c2-D4): 변경 표시를 세우고
    // CompileNow다. 조용한 시간을 기다리지 않고, 훑기가 기준과 같아도 compile한다. compile 중이면
    // 표시가 남아 끝난 뒤 조용한 시간을 지나 한 번 더 돈다. 꺼졌으면 할 일이 없다.
    void CompileScripts() noexcept;

    // 다시 빌드가 도구를 쓴다(b-D7): 돌던 compile을 취소하고 변경 표시를 남긴다. 놓을 때까지
    // compile을 시작하지 않는다. 여러 번 불러도 된다.
    void HoldForRebuild() noexcept;
    // 붙잡기를 놓는다. 남은 표시는 다음 Tick이 compile한다.
    void ReleaseRebuild() noexcept;

    // compile 도구가 돌지 않는지다(취소한 compile은 자식이 끝난 것을 본 뒤에야 참 — 출력 잠금).
    bool IsToolIdle() const noexcept {
        return compile_.State() != ProjectRebuildState::Running;
    }

    // 저장 compile이 켜졌는지다(재료·도구가 있고 Off가 아니며 감시를 잃지 않았다).
    bool IsEnabled() const noexcept {
        return enabled_;
    }

    // 꺼진 까닭이다(켜졌으면 None).
    SparksSaveOffReason OffReason() const noexcept {
        return offReason_;
    }

    // 사용자가 진행 작업을 취소해 자동 compile이 멈췄는지다(c2-D3 — 새 표시·CompileNow가 푼다).
    bool IsAutoCompileSuspended() const noexcept {
        return suspended_;
    }

    // 마지막 compile의 진단 목록이다(32.121절 c2-D1 — Message Log `Sparks` listing의 모델).
    const SparksDiagnosticList& Diagnostics() const noexcept {
        return diagnostics_;
    }

    // 마지막 compile의 진행 작업 id다(작업을 만들지 못했으면 NoProgressTask).
    ProgressTaskId LastTaskId() const noexcept {
        return lastTaskId_;
    }

    // task가 마지막 compile 작업이고 그 compile이 확정한 진단 목록과 함께 실패했는지다
    // (37-EI6f4d.ko.md d3-D3 — 진행 실패 알림이 Show Message Log를 단다). build result 없이 실패해
    // 앞 목록을 둔 compile은 거짓이다(앞 compile의 진단으로 안내하지 않는다 — d3 리뷰 S2).
    bool FailedWithDiagnostics(ProgressTaskId task) const noexcept {
        return task != NoProgressTask && task == lastTaskId_ && lastCommitted_ &&
               lastResult_ == ProjectRebuildState::Failed && !diagnostics_.Diagnostics().IsEmpty();
    }

    // 은퇴 결과 알림(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.127절 d4-D4)을 낼 서비스를
    // 단다(셸 — 저장 compile보다 오래 산다). nullptr은 뗀다(알림 대신 Warning 한 줄).
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // stable ID 은퇴를 다음 compile에 건다(d4-D3). entries는 `<kind>:<manifest 키>`이고 복사한다.
    // 변경 표시를 세우고 멈춤을 푼 뒤 도구가 쉬면 그 자리에서, 아니면 도는 compile이 끝난 뒤
    // 돈다(다시 빌드 창이 붙잡은 동안은 기다린다). 오류: 꺼짐 NotReady, 은퇴가 대기·도는 중
    // Busy, 빈 목록·빈 항목 InvalidArgument, MaxRetireIdsPerCompile개·MaxRetireIdBytes byte를
    // 넘음 CapacityExceeded, 복사 실패 OutOfMemory다(실패면 아무것도 걸지 않는다).
    //
    // 사용 예:
    //   const StringView entries[] = {"field:Game/Hero.Hero.Health"};
    //   if (auto requested = save.RequestRetire(entries); !requested) { /* 알린다 */ }
    Result<void> RequestRetire(Span<const StringView> entries) noexcept;

    // 은퇴가 대기 중이거나 도는 중인지다(행 메뉴 Retire ID 비활성 — d4-D1).
    bool IsRetiring() const noexcept {
        return !retirePending_.IsEmpty() || !retireRunning_.IsEmpty();
    }

    // 감시기가 열렸는지다(Watched).
    bool IsWatching() const noexcept {
        return watcher_.IsOpen();
    }

    // 아직 compile하지 않은 표시가 있거나 compile이 도는지다.
    bool IsDirty() const noexcept {
        return mark_ != SparksSaveMark::None || startupMark_ || !IsToolIdle();
    }

    // 기준 훑기가 지금 원천 상태인지다(b-D8 — 켜졌고 기준이 유효하고 dirty가 아님). 참이면
    // LastScan()을 Tryout 판정에 쓸 수 있다(훑지 않는다).
    bool KnowsSources() const noexcept {
        return enabled_ && baselineValid_ && !IsDirty();
    }

    // 기준 훑기다(Start나 마지막 compile 시작 때 — KnowsSources일 때만 지금 상태).
    const SparksSourceScan& LastScan() const noexcept {
        return baseline_;
    }

    // 끝난 compile 수(시작 실패 포함)와 마지막 결과 상태다(없으면 Idle).
    uint32 CompileCount() const noexcept {
        return compileCount_;
    }

    ProjectRebuildState LastResult() const noexcept {
        return lastResult_;
    }

    // 저장 compile 실행이다(시험이 인자를 본다).
    const ProjectRebuild& Compile() const noexcept {
        return compile_;
    }

private:
    // 끝난 compile의 은퇴 결과다(d4-D4).
    enum class RetireResult : uint8 {
        // 은퇴를 걸지 않은 compile이다.
        None,
        // ids result의 retired가 요청 수와 같다.
        Retired,
        // 거부·쓰기 실패·러너 오류·취소로 은퇴하지 못했다.
        NotRetired,
    };

    void OnOutputLine(StringView line, bool truncated) noexcept override;
    void OnFinished(const ProjectRebuild& rebuild) noexcept override;

    void PollWatch(double nowSeconds) noexcept;
    // 원천을 훑고 원천 폴더 목록을 새로 둔다(성공할 때만 — 32.98절 c-D8).
    Result<void> ScanSources(SparksSourceScan& out) noexcept;
    // 원천 폴더 알림이다(ScanSparksSources visitor — context는 이 객체).
    static void NoteSourceFolder(StringView relativeFolder, void* context) noexcept;
    // 지운 경로(폴더인지 모름)가 원천 폴더이거나 그 조상일 수 있는지다(기준·목록이 없으면 참).
    bool MayHoldSources(StringView relative) const noexcept;
    // 조용한 시간이 지난 표시를 판정해 compile을 시작한다(b-D5).
    void Settle() noexcept;
    void StartCompile() noexcept;
    void Disable(SparksSaveOffReason reason) noexcept;
    // 구조 출력 줄 하나를 사건별로 처리한다(c2-D1).
    void HandleDiagnosticLine() noexcept;
    void HandleUnparsedLine(StringView line, uint32 outOfMemoryBefore) noexcept;
    // 진행 작업이다(c2-D2 — hub가 꺼졌으면 작업 없이 돈다).
    void BeginProgress() noexcept;
    void SetProgressStage(const SparksCompileProgress& progress) noexcept;
    void FinishProgress(const ProjectRebuild& rebuild, RetireResult retire) noexcept;
    // 실패한 compile의 진행 부제다(은퇴 compile이면 d4-D4 글).
    Text FailureDetail(const ProjectRebuild& rebuild, RetireResult retire) const noexcept;
    // 은퇴 결과 중 진행 실패 알림이 내지 않는 것을 직접 알린다(성공·취소, 진행 작업 없는 실패).
    void NotifyRetire(const ProjectRebuild& rebuild, RetireResult retire, bool tracked) noexcept;
    void PostRetireNotice(Text&& text, Text&& detail, bool failed, bool messageLog) noexcept;

    Allocator& allocator_;
    ShellTryoutScripts scripts_;
    StringView tool_;
    StringView sdkRoot_;
    ErrorCode toolProblem_ = ErrorCode::None;
    ProjectRebuild compile_;
    SparksCompileOutput output_;
    SparksDiagnosticList diagnostics_;
    // 도는 compile의 진행 작업이다(hub가 꺼졌거나 시작하지 못했으면 무효).
    ProgressTaskHandle task_;
    ProgressTaskId lastTaskId_ = NoProgressTask;
    // 마지막 compile이 진단 목록을 확정했는지다(취소·build result 없는 실패·시작 실패는 거짓).
    bool lastCommitted_ = false;
    platform::DirectoryWatcher watcher_;
    SparksSourceScan baseline_;
    // 기준 훑기에서 원천이 든 폴더다(상대 경로 — c-D8). 훑는 동안은 scanFolders_에 모은다.
    Array<String> sourceFolders_;
    Array<String> scanFolders_;
    SparksSaveMode mode_ = SparksSaveMode::Off;
    SparksSaveMark mark_ = SparksSaveMark::None;
    SparksSaveOffReason offReason_ = SparksSaveOffReason::Off;
    ProjectRebuildState lastResult_ = ProjectRebuildState::Idle;
    // 마지막 표시 시각과 마지막 Tick 시각이다(단조 초).
    double markedAt_ = 0.0;
    double lastNow_ = 0.0;
    uint32 compileCount_ = 0;
    // 이 compile에서 받은 진단 줄 수다(build result의 diagnostics와 맞춰 본다).
    uint32 diagnosticLines_ = 0;
    bool started_ = false;
    bool enabled_ = false;
    bool baselineValid_ = false;
    // sourceFolders_가 기준 훑기의 원천 폴더 전부인지다(할당 실패면 거짓 — 지우기는 훑어 본다).
    bool foldersKnown_ = false;
    bool scanFoldersFailed_ = false;
    // 시작 판정이 NoProgram·Stale이었다 — 첫 Tick이 변경 표시를 한다(시각이 Tick에서 온다).
    bool startupMark_ = false;
    bool held_ = false;
    // 사용자 취소 뒤 자동 compile을 멈췄다(c2-D3).
    bool suspended_ = false;
    // 이 compile의 사용자 취소를 처리했다(취소한 compile이 끝날 때까지 다시 보지 않는다).
    bool cancelHandled_ = false;
    // 진행 작업을 시작하지 못한 Warning을 남겼다(셸 수명 동안 한 번).
    bool progressWarned_ = false;
    // 다음 compile이 가져갈 은퇴 항목과 도는 compile의 은퇴 항목(그 글을 가리키는 칸)이다(d4-D3).
    Array<String> retirePending_;
    Array<String> retireRunning_;
    Array<StringView> retireViews_;
    EditorNotifications* notifications_ = nullptr;
    // 알림 서비스 없이 은퇴 결과를 버린 Warning을 남겼다(한 번).
    bool noticeWarned_ = false;
    // 소멸 중인지다(종료 때 끝난 은퇴는 알림 대신 Info로 남긴다 — d4 리뷰 N1).
    bool closing_ = false;
    // Poll 실패를 알렸는지다(성공하면 풀린다 — 실패가 이어지는 동안 Warning 한 번).
    bool pollFailureNoted_ = false;
};

} // namespace rocks::editor
