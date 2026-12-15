#pragma once

#include "ShellTryoutSparks.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildListener.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Platform/DirectoryWatch.h>

namespace rocks::editor {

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

// Sparks 저장 compile이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2·f-D3, 32.97절
// EI6f2b — UE가 Blueprint 저장·PIE 전에 컴파일하는 자리). 프로젝트 폴더를 감시해 `.spark`·
// `SparksPackage.json5`가 바뀌면 조용한 시간 뒤 SDK 빌드 도구의 `sparks` 명령(Editor 타깃 —
// ProjectRebuild, 로그 범주 LogSparksSave)을 돌린다. 한 번에 도구 하나다: compile 중 표시는 끝난 뒤
// 다시 돌고, 다시 빌드 창이 붙잡으면(HoldForRebuild) 돌던 compile을 취소하고 놓을 때까지 기다린다.
// 반영·알림은 EI6f2c다(지금은 CompileCount·LastResult만 남긴다).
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
    void Disable() noexcept;

    Allocator& allocator_;
    ShellTryoutScripts scripts_;
    StringView tool_;
    StringView sdkRoot_;
    ErrorCode toolProblem_ = ErrorCode::None;
    ProjectRebuild compile_;
    platform::DirectoryWatcher watcher_;
    SparksSourceScan baseline_;
    // 기준 훑기에서 원천이 든 폴더다(상대 경로 — c-D8). 훑는 동안은 scanFolders_에 모은다.
    Array<String> sourceFolders_;
    Array<String> scanFolders_;
    SparksSaveMode mode_ = SparksSaveMode::Off;
    SparksSaveMark mark_ = SparksSaveMark::None;
    ProjectRebuildState lastResult_ = ProjectRebuildState::Idle;
    // 마지막 표시 시각과 마지막 Tick 시각이다(단조 초).
    double markedAt_ = 0.0;
    double lastNow_ = 0.0;
    uint32 compileCount_ = 0;
    bool started_ = false;
    bool enabled_ = false;
    bool baselineValid_ = false;
    // sourceFolders_가 기준 훑기의 원천 폴더 전부인지다(할당 실패면 거짓 — 지우기는 훑어 본다).
    bool foldersKnown_ = false;
    bool scanFoldersFailed_ = false;
    // 시작 판정이 NoProgram·Stale이었다 — 첫 Tick이 변경 표시를 한다(시각이 Tick에서 온다).
    bool startupMark_ = false;
    bool held_ = false;
    // Poll 실패를 알렸는지다(성공하면 풀린다 — 실패가 이어지는 동안 Warning 한 번).
    bool pollFailureNoted_ = false;
};

} // namespace rocks::editor
