#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/NetRpcSink.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

// 걸린 sink를 없애거나 다른 스레드에서 RPC를 부르면 Fatal로 끝나는지 자식 프로세스로
// 확인한다(Docs/Design/GameNetworking 8.11절).
using namespace rocks;
using reflection_fixture::RpcModel;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace net_rpc_fatal_tests_file {

namespace {

struct Probe {
    const char* mode;
    // Fatal이면 남기는 문장이다. null이면 끝까지 간다.
    const char* fatal;
};

constexpr Probe Probes[] = {
    {"net-rpc-sink-destroyed", "NetRpcSink destroyed while attached to an ObjectRegistry"},
    {"net-rpc-other-thread", "An RPC was sent outside its registry owner thread"},
    {"net-rpc-correct-use", nullptr},
};
constexpr usize ProbeCount = sizeof(Probes) / sizeof(Probes[0]);
// 끝까지 갔다. 시험이 준비하다 실패하면 0으로 끝난다.
constexpr int ProbeFinished = 3;

class DroppingSink final : public NetRpcSink {
public:
    RpcRoute Route(ObjectHandle, uint32) noexcept override {
        return RpcRoute::Dropped;
    }

    void Submit(ObjectHandle, uint32, Span<const void* const>) noexcept override {
    }

    void Fail(ObjectHandle, uint32, ErrorCode) noexcept override {
    }

    uint64 ServerTick() const noexcept override {
        return 0;
    }
};

// Fatal이 나면 돌아오지 않는다.
void Misuse(usize probe, int& result) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<RpcModel>::Register(types));
    ObjectRegistry registry(allocator, types, {0x4e525046, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    auto sink = UniquePtr<DroppingSink>::TryMake(allocator);
    REQUIRE(sink);
    REQUIRE(registry.SetNetRpcSink(access, sink.Value().Get()));
    {
        auto created = registry.NewObject<RpcModel>(access, TypeIdOf<RpcModel>(), {}, {});
        REQUIRE(created);
        auto borrow = registry.Resolve<RpcModel>(access, created.Value().Handle());
        REQUIRE(borrow);
        RpcModel& model = *borrow.Value().Get().Value();
        const auto send = [](void* user) noexcept {
            static_cast<RpcModel*>(user)->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
        };
        if (probe == 0) {
            sink.Value().Reset();
        } else if (probe == 1) {
            platform::Thread thread;
            REQUIRE(thread.Start(send, &model) == platform::ThreadStatus::Success);
            REQUIRE(thread.Join() == platform::ThreadStatus::Success);
        } else {
            send(&model);
        }
    }

    REQUIRE(registry.SetNetRpcSink(access, nullptr));
    REQUIRE(registry.Shutdown(access));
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

TEST(NetRpc_MisuseIsFatal) {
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

} // namespace net_rpc_fatal_tests_file
