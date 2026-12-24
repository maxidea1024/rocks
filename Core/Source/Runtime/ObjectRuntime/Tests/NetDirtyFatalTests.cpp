#include "NetDirtyTestSupport.h"

#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// 복제 필드를 소유 스레드 밖에서 쓰면 Fatal로 끝나는지 자식 프로세스로 확인한다
// (Docs/Design/GameNetworking 6.16절). 표시 목록을 두 스레드가 고치면 변경이 조용히 사라진다.
using namespace rocks;
using namespace rocks::net_dirty_test;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace net_dirty_fatal_tests_file {

namespace {

constexpr char ProbeMode[] = "net-dirty-other-thread";

// Fatal이 나면 돌아오지 않는다. 0으로 끝나면 부모가 실패로 본다.
int OtherThreadProbe(int, const char* const*) noexcept {
    rocks::test::PrepareFatalTestProcess();
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, root.Handle()));
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* raw) noexcept { (void)static_cast<ReplicatedWriter*>(raw)->SetSpeed(5); },
                &scene.Get(root)) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    return 0;
}

const bool ProbeRegistered = rocks::test::RegisterProcessProbe(ProbeMode, &OtherThreadProbe);

} // namespace

TEST(NetDirty_ReplicatedWritesOnOtherThreadsAreFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbeRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                   {ProbeMode, sizeof(ProbeMode) - 1}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    char error[4096] = {};
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    REQUIRE((run.status && !run.timedOut));
    CHECK((run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0));
    CHECK(strstr(error, "A replicated field was written outside its registry owner thread") !=
          nullptr);
}

} // namespace net_dirty_fatal_tests_file
