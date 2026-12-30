#include "../../EditorBackend/Tests/FakeProjectBuildProcess.h"
#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ProjectRebuildToolGate.h"
#include "../Private/Shell/ShellSparksSave.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/DirectoryWatch.h>
#include <TestSupport/Test.h>

// 다시 빌드 창의 저장 compile 붙잡기 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.97절
// b-D7, 32.98절 c-D8): 창 단계와 빌드 도구 상태만으로 놓는 때가 정해진다. 저장 compile은 감시 없이
// (Manual) 가짜 도구 process로 돈다.
namespace project_rebuild_tool_gate_tests_file {

using namespace rocks;
using namespace rocks::editor;
using project_build_test::FakeBuildProcess;
using sparks_scan_test::SparksScanProject;

namespace {

constexpr int64 GateSourceTicks = 638000001500000000;
constexpr StringView GateTool = "Sdk/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe";
constexpr StringView GateSdkRoot = "Sdk";
// 조용한 시간보다 긴 간격(초)이다.
constexpr double GateLongWait = 0.5;

// 시험 하나의 재료다(원천 하나 — 목록이 없어 시작 판정이 첫 Tick에 compile을 표시한다).
struct GateScene {
    explicit GateScene(const char* tag) noexcept
        : project(tag), save(allocator, process,
                             ShellTryoutScripts{.projectDirectory = project.Root(),
                                                .projectName = "Cave",
                                                .configuration = "Debug"},
                             GateTool, GateSdkRoot) {
        process.resetOnStart = true;
        // 러너는 정상 취소(입력 닫기)를 받으면 곧 끝난다(ScriptRuntime 32.122절 M1).
        process.exitOnStop = true;
        ready = project.made && project.Write("Scripts/Main.spark", GateSourceTicks, "fn main") &&
                project.Write("Scripts/SparksPackage.json5", GateSourceTicks, "{}") &&
                static_cast<bool>(save.Start(SparksSaveMode::Manual));
        gate.SetSave(&save);
    }

    // 원천 변경을 표시하고 조용한 시간 뒤 Tick한다(compile이 시작된다).
    void ChangeAndSettle(double now) noexcept {
        platform::DirectoryChange change;
        change.kind = platform::DirectoryChangeKind::Modified;
        change.entry = platform::DirectoryEntryKind::File;
        change.path = "Scripts/Main.spark";
        change.pathBytes = StringView(change.path).ByteCount();
        (void)save.NoteChange(change, now);
        save.Tick(now + GateLongWait);
    }

    SystemAllocator allocator;
    SparksScanProject project;
    FakeBuildProcess process;
    ShellSparksSave save;
    ProjectRebuildToolGate gate;
    bool ready = false;
};

} // namespace

// 저장 compile이 없으면 언제나 바로 띄운다.
TEST(ProjectRebuildToolGate_WithoutSave) {
    ProjectRebuildToolGate gate;
    CHECK(gate.Acquire());
    CHECK(!gate.IsWaiting());
    CHECK(!gate.TakeReady());
    gate.Update(ProjectRebuildPhase::Prompt, false);
}

// compile 중 Rebuild는 취소한 compile이 끝나기를 기다린다. 기다리는 동안 취소하면(Prompt) 놓이고
// 취소로 남은 표시를 다음 Tick이 compile한다.
TEST(ProjectRebuildToolGate_CancelWhileWaiting) {
    GateScene scene("gate-cancel");
    REQUIRE(scene.ready);
    scene.save.Tick(1.0);
    scene.save.Tick(1.0 + GateLongWait);
    REQUIRE(scene.process.starts == 1);

    CHECK(!scene.gate.Acquire());
    CHECK(scene.gate.IsWaiting());
    CHECK(scene.gate.IsHeld());
    CHECK(scene.process.stopRequests == 1);
    CHECK(scene.process.terminates == 0);
    CHECK(!scene.gate.TakeReady());
    scene.gate.Update(ProjectRebuildPhase::Building, false);
    CHECK(scene.gate.IsWaiting());

    scene.gate.Update(ProjectRebuildPhase::Prompt, false);
    CHECK(!scene.gate.IsWaiting());
    CHECK(!scene.gate.IsHeld());
    // 취소한 compile이 끝난 것을 보고, 남은 표시(붙잡을 때 — 조용한 시간이 지났다)로 다시 돈다.
    scene.save.Tick(2.0);
    CHECK(scene.save.CompileCount() == 1);
    CHECK(scene.save.LastResult() == ProjectRebuildState::Cancelled);
    CHECK(scene.process.starts == 2);
}

// 기다림이 풀리면 TakeReady가 한 번 참이다. 빌드 도구가 도는 동안은 Prompt여도(창을 닫아 취소)
// 붙잡고, 도구가 끝나면 놓는다. 시작 실패(Prompt·도구 없음)는 바로 놓는다.
TEST(ProjectRebuildToolGate_WaitThenBuild) {
    GateScene scene("gate-build");
    REQUIRE(scene.ready);
    scene.save.Tick(1.0);
    scene.save.Tick(1.0 + GateLongWait);
    REQUIRE(scene.process.starts == 1);
    CHECK(!scene.gate.Acquire());
    scene.save.Tick(2.0);
    CHECK(scene.gate.TakeReady());
    CHECK(!scene.gate.TakeReady());
    CHECK(!scene.gate.IsWaiting());

    scene.gate.Update(ProjectRebuildPhase::Building, true);
    scene.gate.Update(ProjectRebuildPhase::Prompt, true);
    CHECK(scene.gate.IsHeld());
    scene.save.Tick(2.0 + GateLongWait);
    CHECK(scene.process.starts == 1);
    scene.gate.Update(ProjectRebuildPhase::Prompt, false);
    CHECK(!scene.gate.IsHeld());
    scene.save.Tick(3.0);
    CHECK(scene.process.starts == 2);
    scene.process.Exit(0);
    scene.save.Tick(3.1);

    // 쉬는 저장 compile이면 바로 띄우고, 시작 실패는 놓는다.
    CHECK(scene.gate.Acquire());
    CHECK(scene.gate.IsHeld());
    scene.gate.Update(ProjectRebuildPhase::Prompt, false);
    CHECK(!scene.gate.IsHeld());
}

// 빌드가 끝나 다시 띄우는 중(Relaunching)에는 셸이 닫히므로 놓지 않는다. 다시 띄우기가 실패하면
// (RelaunchFailed) 놓는다.
TEST(ProjectRebuildToolGate_RelaunchKeepsHold) {
    GateScene scene("gate-relaunch");
    REQUIRE(scene.ready);
    scene.save.Tick(1.0);
    CHECK(scene.gate.Acquire());
    scene.gate.Update(ProjectRebuildPhase::Building, true);
    scene.gate.Update(ProjectRebuildPhase::Relaunching, false);
    CHECK(scene.gate.IsHeld());
    scene.ChangeAndSettle(2.0);
    CHECK(scene.process.starts == 0);

    scene.gate.Update(ProjectRebuildPhase::RelaunchFailed, false);
    CHECK(!scene.gate.IsHeld());
    scene.save.Tick(3.0);
    CHECK(scene.process.starts == 1);
}

} // namespace project_rebuild_tool_gate_tests_file
