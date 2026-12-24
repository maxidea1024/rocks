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

struct Probe {
    const char* mode;
    bool isFatal;
};

constexpr Probe Probes[] = {
    {"net-dirty-setter-other-thread", true},
    {"net-dirty-container-other-thread", true},
    // 복제하지 않는 객체다.
    {"net-dirty-unwatched-other-thread", false},
    // 소유 스레드다.
    {"net-dirty-same-thread", false},
};
constexpr usize ProbeCount = sizeof(Probes) / sizeof(Probes[0]);
// 끝까지 갔다. 시험이 준비하다 실패하면 0으로 끝난다.
constexpr int ProbeFinished = 3;

void WriteSpeed(void* raw) noexcept {
    (void)static_cast<ReplicatedWriter*>(raw)->SetSpeed(5);
}

void WriteOrder(void* raw) noexcept {
    (void)static_cast<ReplicatedInventory*>(raw)->order.TryPushBack(5);
}

// Fatal이 나면 돌아오지 않는다.
void WriteReplicatedField(usize probe, int& result) noexcept {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto writer = scene.Make<ReplicatedWriter>();
    auto inventory = scene.Make<ReplicatedInventory>();
    if (probe != 2) {
        REQUIRE(scene.registry.WatchNetDirty(scene.access, writer.Handle()));
        REQUIRE(scene.registry.WatchNetDirty(scene.access, inventory.Handle()));
    }

    void (*write)(void*) noexcept = probe == 1 ? &WriteOrder : &WriteSpeed;
    void* target = probe == 1 ? static_cast<void*>(&scene.Get(inventory))
                              : static_cast<void*>(&scene.Get(writer));
    if (probe == 3) {
        write(target);
        REQUIRE(scene.sink.marks == 1);
    } else {
        platform::Thread thread;
        REQUIRE(thread.Start(write, target) == platform::ThreadStatus::Success);
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    }

    result = ProbeFinished;
}

int WriteProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    int result = 0;
    for (int argument = 0; argument < argc; ++argument) {
        for (usize probe = 0; probe < ProbeCount; ++probe) {
            if (strcmp(argv[argument], Probes[probe].mode) == 0) {
                WriteReplicatedField(probe, result);
                return result;
            }
        }
    }

    return result;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &WriteProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

} // namespace

TEST(NetDirty_ReplicatedWritesOnOtherThreadsAreFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbesRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    for (const Probe& probe : Probes) {
        const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                       {probe.mode, strlen(probe.mode)}};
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
        const bool finished =
            run.exit.kind == platform::ProcessExitKind::Exited && run.exit.code == ProbeFinished;
        const bool reported =
            strstr(error, "A replicated field was written outside its registry owner thread") !=
            nullptr;
        CHECK((finished == !probe.isFatal && reported == probe.isFatal));
    }
}

} // namespace net_dirty_fatal_tests_file
