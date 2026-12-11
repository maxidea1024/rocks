#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace rocks::test {
platform::PathStyle ExpectedHostPathStyle() noexcept;
} // namespace rocks::test

using namespace rocks;

// 분리 실행(Platform/Process.h LaunchDetachedProcess, Docs/Design/PlatformLayer.ko.md 분리 실행)을
// 실제 OS 프로세스로 검사한다. 분리 자식은 이 실행 파일의 "wait-gate <gate>" probe(ProcessProbe.cpp)로,
// 시험이 gate 파일을 지워 끝을 정한다(시간 경쟁 없음). 지원해야 하는 플랫폼(Windows·macOS)에서
// Unsupported면 실패이고, 그 밖은 Unsupported만 확인한다.
namespace detached_process_tests_file {

using namespace rocks::platform;
using namespace rocks::test;

namespace {

// 분리 자식이 끝나기를 기다리는 회귀 한도다(10분 — 시험 실행기 바깥 한도보다 짧게).
constexpr uint32 GoneTimeout = 600'000;

// 지금 폴더 아래 gate 파일이다. 소멸 때 지운다(Release로 먼저 지울 수 있다).
struct Gate {
    char path[128]{};
    bool made = false;

    bool Make(const char* tag) noexcept {
        const int written = snprintf(path, sizeof(path), "rocks-detach-%s-%llu", tag,
                                     static_cast<unsigned long long>(MonotonicNanoseconds()));
        if (written <= 0 || static_cast<usize>(written) >= sizeof(path)) {
            return false;
        }

        File file;
        made = file.Open(PhysicalFileSystem(), path, strlen(path), FileOpenMode::CreateAlways) &&
               file.Close();
        return made;
    }

    bool Release() noexcept {
        if (!made) {
            return true;
        }

        made = false;
        return static_cast<bool>(PhysicalFileSystem().Delete(path, strlen(path)));
    }

    ~Gate() noexcept {
        (void)Release();
    }
};

// 이 실행 파일을 "--process-probe <mode> <gate>"로 띄우는 입력이다(표준 스트림 Null).
struct ProbeLaunch {
    char executable[4096]{};
    usize executableBytes = 0;
    ProcessArgument arguments[3]{};

    bool Prepare(const char* mode, const char* gate) noexcept {
        if (!GetExecutablePath(executable, sizeof(executable), executableBytes)) {
            return false;
        }

        arguments[0] = {"--process-probe", 15};
        arguments[1] = {mode, strlen(mode)};
        arguments[2] = {gate, strlen(gate)};
        return true;
    }

    ProcessStartInfo Info() const noexcept {
        ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = 3;
        info.input = ProcessStreamMode::Null;
        info.output = ProcessStreamMode::Null;
        info.error = ProcessStreamMode::Null;
        return info;
    }
};

bool IsWindows() noexcept {
    return ExpectedHostPathStyle() == PathStyle::Windows;
}

// "<pid> <bound>\n" 한 줄을 읽는다.
bool ReadDetachLine(Process& process, uint32& processId, bool& bound) noexcept {
    char line[64]{};
    usize used = 0;
    while (used < sizeof(line) - 1u && memchr(line, '\n', used) == nullptr) {
        const auto read = process.Read(ProcessStream::Output, line + used,
                                       sizeof(line) - 1u - used, InfiniteTimeout);
        if (!read.status) {
            return false;
        }

        used += read.bytes;
    }

    char* end = nullptr;
    processId = static_cast<uint32>(strtoul(line, &end, 10));
    bound = end != nullptr && strtol(end, nullptr, 10) == 1;
    return processId != 0;
}

} // namespace

// 분리 자식은 handle 없이 돌고, gate를 지우면 스스로 끝난다.
TEST(Process_DetachedChildRunsUntilItsGateOpens) {
    Gate gate;
    REQUIRE(gate.Make("direct"));
    ProbeLaunch launch;
    REQUIRE(launch.Prepare("wait-gate", gate.path));
    DetachedProcess launched;
    const FileStatus started = LaunchDetachedProcess(launch.Info(), launched);
    if (!ProcessSpawnExpected()) {
        CHECK(started.code == FileCode::Unsupported && launched.processId == 0);
        return;
    }

    REQUIRE(started);
    REQUIRE(launched.processId != 0);
    ProcessWatch watch(launched.processId);
    CHECK(IsProcessRunning(launched.processId));
    REQUIRE(gate.Release());
    CHECK(watch.WaitGone(GoneTimeout));
}

// Process 자식이 띄운 분리 손자: Windows는 Process job이 breakaway를 허용하지 않으므로 job에 남고
// (boundToParentJob) 부모 Process의 Close와 함께 끝난다. macOS는 새 세션이라 Close 뒤에도 산다.
TEST(Process_DetachedGrandchildAndTheParentJob) {
    Gate gate;
    REQUIRE(gate.Make("nested"));
    ProbeLaunch launch;
    REQUIRE(launch.Prepare("detach-gated", gate.path));
    ProcessStartInfo info = launch.Info();
    info.output = ProcessStreamMode::Pipe;
    Process child;
    const FileStatus started = child.Start(info);
    if (!ProcessSpawnExpected()) {
        CHECK(started.code == FileCode::Unsupported);
        return;
    }

    REQUIRE(started);
    uint32 grandchild = 0;
    bool bound = false;
    REQUIRE(ReadDetachLine(child, grandchild, bound));
    ProcessWatch watch(grandchild);
    REQUIRE(child.Wait(InfiniteTimeout) == WaitResult::Signaled);
    ProcessExit exit;
    REQUIRE(child.GetExit(exit));
    CHECK(exit.kind == ProcessExitKind::Exited && exit.code == 0);
    CHECK(IsProcessRunning(grandchild));
    if (IsWindows()) {
        CHECK(bound);
        child.Close();
        CHECK(watch.WaitGone(GoneTimeout));
        return;
    }

    CHECK(!bound);
    child.Close();
    CHECK(IsProcessRunning(grandchild));
    REQUIRE(gate.Release());
    CHECK(watch.WaitGone(GoneTimeout));
}

// 표준 스트림은 셋 다 Null이어야 하고 오류를 출력에 합칠 수 없다.
TEST(Process_DetachedRejectsConnectedStreams) {
    ProbeLaunch launch;
    REQUIRE(launch.Prepare("wait-gate", "unused"));
    struct Case {
        ProcessStreamMode input;
        ProcessStreamMode output;
        ProcessStreamMode error;
        bool merge;
    };
    const Case cases[] = {
        {ProcessStreamMode::Pipe, ProcessStreamMode::Null, ProcessStreamMode::Null, false},
        {ProcessStreamMode::Null, ProcessStreamMode::Pipe, ProcessStreamMode::Null, false},
        {ProcessStreamMode::Null, ProcessStreamMode::Null, ProcessStreamMode::Inherit, false},
        {ProcessStreamMode::Inherit, ProcessStreamMode::Null, ProcessStreamMode::Null, false},
        {ProcessStreamMode::Null, ProcessStreamMode::Null, ProcessStreamMode::Null, true},
    };
    for (const Case& test : cases) {
        ProcessStartInfo info = launch.Info();
        info.input = test.input;
        info.output = test.output;
        info.error = test.error;
        info.mergeErrorIntoOutput = test.merge;
        DetachedProcess launched;
        launched.processId = 7;
        CHECK(LaunchDetachedProcess(info, launched).code == FileCode::InvalidArgument);
        CHECK(launched.processId == 0 && !launched.boundToParentJob);
    }

    ProcessStartInfo empty = launch.Info();
    empty.executableBytes = 0;
    DetachedProcess launched;
    CHECK(LaunchDetachedProcess(empty, launched).code == FileCode::InvalidArgument);
}

} // namespace detached_process_tests_file
