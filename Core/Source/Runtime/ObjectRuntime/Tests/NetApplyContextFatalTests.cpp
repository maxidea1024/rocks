#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/NetApplyContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

// 받은 값의 통지를 묶음이나 막기 안에서 부르거나 막기를 겹치면 Fatal로 끝나는지 자식 프로세스로
// 확인한다(Docs/Design/GameNetworking 6.19절). 통지가 조용히 밀리거나 사라지면 안 된다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace net_apply_context_fatal_tests_file {

namespace {

struct Probe {
    const char* mode;
    // Fatal이면 남기는 문장이다. null이면 끝까지 간다.
    const char* fatal;
};

constexpr Probe Probes[] = {
    {"net-apply-in-group", "NotifyReplicated was called inside a NotifyGroup"},
    {"net-apply-in-suppression", "NotifyReplicated was called inside a NotifyGroup"},
    {"net-apply-nested-suppression", "NotifySuppression was nested"},
    {"net-apply-one-after-another", nullptr},
};
constexpr usize ProbeCount = sizeof(Probes) / sizeof(Probes[0]);
// 끝까지 갔다. 시험이 준비하다 실패하면 0으로 끝난다.
constexpr int ProbeFinished = 3;

// Fatal이 나면 돌아오지 않는다.
void Misuse(usize probe, int& result) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ObjectRegistry registry(allocator, types, {0x4e414654, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    const ObjectHandle object{};
    const Guid field{1, 2};
    const NetApplyContext context;
    if (probe == 0) {
        auto group = registry.BeginNotifyGroup(access);
        REQUIRE(group);
        (void)registry.NotifyReplicated(access, object, field, context);
    } else if (probe == 1) {
        auto quiet = registry.SuppressNotifications(access, object, field);
        (void)registry.NotifyReplicated(access, object, field, context);
    } else if (probe == 2) {
        auto outer = registry.SuppressNotifications(access, object, field);
        auto inner = registry.SuppressNotifications(access, object, field);
    } else {
        {
            auto first = registry.SuppressNotifications(access, object, field);
        }
        {
            auto second = registry.SuppressNotifications(access, object, field);
        }
        // 없는 객체의 통지는 오류로 돌아온다.
        CHECK(!registry.NotifyReplicated(access, object, field, context));
    }

    result = ProbeFinished;
}

int MisuseProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    int result = 0;
    for (int argument = 0; argument < argc; ++argument) {
        for (usize probe = 0; probe < ProbeCount; ++probe) {
            if (strcmp(argv[argument], Probes[probe].mode) == 0) {
                Misuse(probe, result);
                return result;
            }
        }
    }

    return result;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &MisuseProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

} // namespace

TEST(NetApplyContext_MisuseIsFatal) {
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
        const bool reported = probe.fatal != nullptr && strstr(error, probe.fatal) != nullptr;
        CHECK(finished == (probe.fatal == nullptr));
        CHECK(reported == (probe.fatal != nullptr));
    }
}

} // namespace net_apply_context_fatal_tests_file
