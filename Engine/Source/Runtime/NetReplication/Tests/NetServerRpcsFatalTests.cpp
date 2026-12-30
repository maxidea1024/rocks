#include "NetRpcTestSupport.h"

#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <Core/Memory/UniquePtr.h>
#include <string.h>

// RPC의 본문과 알림에서 NetServerRpcs를 다시 쓰면 Fatal로 끝나는지 자식 프로세스로
// 확인한다(Docs/Design/GameNetworking 8.16절). 읽던 frame과 돌던 대기열이 조용히 깨지는 일을
// 막는다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test {
namespace net_server_rpcs_fatal_tests_file {

using namespace reflection_fixture;

// 끝까지 갔다. 시험이 준비하다 실패하면 0으로 끝난다.
constexpr int ProbeFinished = 3;

enum class Inner : uint8 {
    Read,
    Run,
    Add,
    Destroy,
    Allowed, // 설정과 지우기는 불러도 된다
};

struct Probe {
    const char* mode;
    // 참이면 본문이 아니라 위반의 알림에서 부른다.
    bool notice;
    Inner inner;
};

constexpr Probe Probes[] = {
    {"net-server-rpcs-read-in-body", false, Inner::Read},
    {"net-server-rpcs-run-in-body", false, Inner::Run},
    {"net-server-rpcs-add-in-body", false, Inner::Add},
    {"net-server-rpcs-destroy-in-body", false, Inner::Destroy},
    {"net-server-rpcs-allowed-in-body", false, Inner::Allowed},
    {"net-server-rpcs-read-in-notice", true, Inner::Read},
    {"net-server-rpcs-run-in-notice", true, Inner::Run},
    {"net-server-rpcs-allowed-in-notice", true, Inner::Allowed},
};

class ReentryHost final : public NetServerRpcHost {
public:
    ReentryHost(RpcBed& bed, const Probe& probe) noexcept : bed_(&bed), probe_(&probe) {
        auto made = UniquePtr<NetServerRpcs>::TryMake(NetAllocator(), bed.server.replication,
                                                      bed.server.registry, bed.server.access, *this,
                                                      NetServerRpcsDesc{});
        REQUIRE(made);
        rpcs = Move(made.Value());
        REQUIRE(rpcs->AddConnection(bed.connection, bed.now));
    }

    void Enter() noexcept {
        entered = true;
        const uint8 nothing[2] = {};
        NetBitReader reader{Span<const uint8>(nothing)};
        switch (probe_->inner) {
        case Inner::Read:
            (void)rpcs->ReadFrame(bed_->connection, reader, bed_->now, bed_->tick);
            break;
        case Inner::Run:
            rpcs->Run(bed_->now);
            break;
        case Inner::Add:
            (void)rpcs->AddConnection(bed_->connection + 1, bed_->now);
            break;
        case Inner::Destroy:
            rpcs.Reset();
            break;
        case Inner::Allowed:
            rpcs->SetSettings({});
            rpcs->SetStarted(bed_->connection);
            rpcs->RemoveConnection(bed_->connection);
            rpcs->Clear();
            break;
        }
    }

    bool FindSender(uint32, NetRpcSender& sender) noexcept override {
        sender = {.player = bed_->player.Handle(), .connection = 1};
        return true;
    }

    bool CanRun(ObjectHandle) noexcept override {
        return true;
    }

    void OnViolation(uint32, StringView, StringView) noexcept override {
        Enter();
    }

    void OnFlood(uint32, StringView) noexcept override {
    }

    void OnValidationFailed(uint32, StringView) noexcept override {
    }

    UniquePtr<NetServerRpcs> rpcs;
    bool entered = false;

private:
    RpcBed* bed_;
    const Probe* probe_;
};

int EnterTwice(const Probe& probe) noexcept {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    ReentryHost host(bed, probe);
    if (!probe.notice) {
        host.rpcs->SetStarted(bed.connection); // 아니면 시작 전에 보낸 위반이다
    }

    RpcCommands& theirs = bed.server.Get(object.root);
    theirs.hookUser = &host;
    theirs.hook = [](RpcCommands&, int32, void* user) noexcept {
        static_cast<ReentryHost*>(user)->Enter();
    };
    bed.On<RpcCommands>(object.id)->SendStep(1);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket packet;
    bed.Write(packet);
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (frame.kind == NetFrameKind::Rpc) {
            NetBitReader reader(frame.content);
            (void)host.rpcs->ReadFrame(bed.connection, reader, bed.now, bed.tick);
        }
    }

    host.rpcs->Run(bed.now);
    bed.Resolve(packet, true);
    return host.entered ? ProbeFinished : 0;
}

int ReentryProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    for (int argument = 0; argument < argc; ++argument) {
        for (const Probe& probe : Probes) {
            if (strcmp(argv[argument], probe.mode) == 0) {
                return EnterTwice(probe);
            }
        }
    }

    return 0;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &ReentryProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

TEST(NetServerRpcs_UsingItFromItsOwnCallsIsFatal) {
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
            strstr(error, "NetServerRpcs was used again while an RPC was running or being read") !=
            nullptr;
        const bool allowed = probe.inner == Inner::Allowed;
        CHECK((finished == allowed && reported == !allowed));
    }
}

} // namespace net_server_rpcs_fatal_tests_file
} // namespace rocks::net::test
