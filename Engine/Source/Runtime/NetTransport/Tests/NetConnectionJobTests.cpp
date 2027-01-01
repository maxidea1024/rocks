#include "NetJobTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetPacketWriter.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;

} // namespace rocks::test

// 연결마다의 패킷을 작업이 만들고, 소켓에 내는 것과 끝냄을 송신의 끝으로 미루는 규칙이다
// (Docs/Design/GameNetworking 7.35·7.39절).
namespace rocks::net::test {
namespace net_connection_job_tests_file {
namespace {

constexpr uint32 ClientCount = 8;
constexpr uint32 MostConnections = ClientCount + 1; // 번호는 1부터다
constexpr uint32 TicksPerSecond = 60;
constexpr uint64 Millisecond = 1'000'000;

enum class Notice : uint8 {
    Lost,
    Closed,
    Closing,
    Opened,
    Arrived,
    Delivered,
    Unstable,
    Stable,
    Written // 연결의 것이 아니다. 송신 하나의 WriteFrames가 모두 끝났다
};

struct NoticeRow {
    uint32 connection = 0;
    Notice notice = Notice::Lost;

    bool operator==(const NoticeRow&) const noexcept = default;
};

// 서버의 위 계층이다. WriteFrames는 작업에서 불리므로 그 연결의 칸만 고친다.
struct Writer final : public NetConnectionClient {
    explicit Writer(Allocator& allocator) noexcept : notices(allocator) {
    }

    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        (void)reader.ReadBits(32);
        return NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet, uint32) noexcept override {
        const uint32 id = connection.Id();
        if (id >= MostConnections || !isWriting) {
            return false;
        }

        if (clock != nullptr) {
            clock->Advance(Millisecond);
            wroteNs = clock->NowNs();
        }

        const uint32 value = ++written[id];
        packet.BeginFrame(NetFrameKind::Datagram).WriteBits(value, 32);
        packet.Track({.kind = 1, .id = id, .first = value});
        CHECK(packet.EndFrame());
        return value % 3 != 0; // 한 송신에 셋씩 만든다
    }

    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override {
        const uint32 id = connection.Id();
        CHECK(connection.State() != NetConnectionState::Closed);
        isStampedLate = isStampedLate && (clock == nullptr || fate.sentNs >= wroteNs);
        for (const NetPacketItem& item : fate.items) {
            CHECK(item.id == id);
            ++fates[id];
            if (isNoting && (!fate.delivered || notesAll)) {
                CHECK(notices.TryPushBack({id, fate.delivered ? Notice::Arrived : Notice::Lost}));
            }
        }
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        const uint32 id = connection.Id();
        if (isNoting && (state != NetConnectionState::Open || notesAll)) {
            const Notice notice = state == NetConnectionState::Closed ? Notice::Closed
                                  : state == NetConnectionState::Open ? Notice::Opened
                                                                      : Notice::Closing;
            CHECK(notices.TryPushBack({id, notice}));
        }

        if (state == NetConnectionState::Closed && id < MostConnections) {
            ++closed[id];
            reasons[id] = connection.CloseReason();
        }

        if (state == NetConnectionState::Closed && id == closesOthersAt) {
            // 뒤의 것은 이 송신에서 끝나지만 아직 끝나지 않은 모습이다. 이미 정한 까닭은 바뀌지
            // 않는다.
            NetConnection* finishing = endpoint->FindConnection(5);
            NetConnection* open = endpoint->FindConnection(7);
            CHECK((finishing != nullptr && open != nullptr));
            CHECK(finishing->State() == NetConnectionState::Open);
            CHECK(finishing->Messages().QueuedBytes() != 0);
            finishing->Close(NetCloseReason::Kicked);
            finishing->CloseAfterMessages(NetCloseReason::Quit);
            CHECK(finishing->State() == NetConnectionState::Open);
            open->Close(NetCloseReason::Kicked);
            CHECK(open->State() == NetConnectionState::Closing);
        }
    }

    void OnFramesWritten() noexcept override {
        CHECK(!NetJobRunner::IsInJob());
        if (isNoting) {
            CHECK(notices.TryPushBack({0, Notice::Written}));
            // 끝난 연결도 아직 있다. 없애고 통계를 게시하는 것은 이 뒤다.
            CHECK((closesOthersAt == 0 || endpoint->FindConnection(closesOthersAt) != nullptr));
        }
    }

    void OnMessageDelivered(NetConnection& connection, uint32) noexcept override {
        if (notesAll) {
            CHECK(notices.TryPushBack({connection.Id(), Notice::Delivered}));
        }
    }

    void OnStabilityChanged(NetConnection& connection, bool isUnstable) noexcept override {
        if (notesAll) {
            CHECK(notices.TryPushBack(
                {connection.Id(), isUnstable ? Notice::Unstable : Notice::Stable}));
        }
    }

    uint32 written[MostConnections] = {};
    uint32 fates[MostConnections] = {};
    uint32 closed[MostConnections] = {};
    NetCloseReason reasons[MostConnections] = {};
    Array<NoticeRow> notices;
    NetEndpoint* endpoint = nullptr;
    NetMemoryNetwork* clock = nullptr;
    uint64 wroteNs = 0;
    uint32 closesOthersAt = 0;
    bool isWriting = false;
    bool isNoting = false;
    // 잃음과 끝남 말고도 모두 적는다.
    bool notesAll = false;
    bool isStampedLate = true;
};

struct Reader final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        (void)reader.ReadBits(32);
        ++frames;
        return NetFrameOutcome::Accepted;
    }

    uint32 frames = 0;
};

// 0은 번호 순, 1은 섞은 순서, 2는 다른 스레드, 3은 worker 넷이다.
constexpr uint32 Modes = 4;

void SetMode(NetJobRunner& runner, uint32 mode, NetJobWorkers& workers) noexcept {
    runner.SetWorkers(&workers.scheduler);
    if (mode == 1) {
        runner.SetShuffled(11, 4);
    } else if (mode == 2) {
        runner.SetElsewhere();
    } else if (mode == 3) {
        runner.SetParallel();
    } else {
        runner.SetSerial();
    }
}

bool IsEveryoneOpen(NetConnectionBed& bed) noexcept {
    uint32 count = 0;
    bed.Server().ForEachConnection([&](NetConnection& connection) noexcept {
        count += connection.State() == NetConnectionState::Open ? 1 : 0;
    });
    return count == ClientCount;
}

constexpr char ProbeMode[] = "net-connection-jobs";
constexpr int ScenarioArgument = 3;

// 작업 안에서 하면 안 되는 일을 한다.
struct Offender final : public NetConnectionClient {
    bool WriteFrames(NetConnection& connection, NetPacketWriter&, uint32 worker) noexcept override {
        if (scenario == "worker") {
            NetJobRunner::RequireWorker(worker + 1, "another worker");
        } else if (scenario == "close") {
            connection.Close(NetCloseReason::Quit);
        } else if (scenario == "message") {
            const uint8 message[] = {1};
            (void)connection.TrySendMessage(Span<const uint8>(message));
        } else if (scenario == "later") {
            connection.CloseAfterMessages(NetCloseReason::Quit);
        } else if (scenario == "rate") {
            connection.SetMaxSendRate(1'000);
        } else if (scenario == "raw") {
            const uint8 raw[] = {200, 1};
            (void)endpoint->TrySendRaw(endpoint->LocalAddress(), Span<const uint8>(raw));
        } else if (scenario == "receive") {
            (void)endpoint->Receive(NetTick{1});
        } else if (scenario == "send") {
            (void)endpoint->Send(NetTick{1});
        } else if (scenario == "connect") {
            (void)endpoint->TryConnect(endpoint->LocalAddress(), endpoint->PublicKey());
        } else if (scenario == "rebind") {
            (void)endpoint->TryRebind();
        } else if (scenario == "pause") {
            endpoint->PauseReceiving();
        } else if (scenario == "resume") {
            (void)endpoint->TryResumeReceiving();
        } else if (scenario == "nested") {
            endpoint->Jobs().Run(1, [](usize, uint32) noexcept {});
        }

        return false;
    }

    StringView scenario;
    NetEndpoint* endpoint = nullptr;
};

int JobProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    if (argc <= ScenarioArgument) {
        return 0;
    }

    Offender server;
    Reader client;
    NetConnectionBed bed;
    if (!bed.TryInitialize({}, server, client) || !bed.TryConnectAll()) {
        return 0;
    }

    server.endpoint = &bed.Server();
    server.scenario = StringView(argv[ScenarioArgument], strlen(argv[ScenarioArgument]));
    bed.Run(TicksPerSecond);
    return 0;
}

const bool ProbeRegistered = rocks::test::RegisterProcessProbe(ProbeMode, &JobProbe);

void CheckFatal(const char* scenario, const char* message) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbeRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                   {ProbeMode, sizeof(ProbeMode) - 1},
                                                   {scenario, strlen(scenario)}};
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
    CHECK(strstr(error, message) != nullptr);
}

} // namespace

// 가는 중인 것을 둔 채 세 길로 한 송신에서 끝난다: 닫기를 다 보냄, 번호를 다 씀, 봉인하지 못함.
// 결말과 알림은 한 번씩, 연결 순으로 온다.
TEST(NetConnectionJobs_ConnectionsFinishInOrderAfterTheirFates) {
    SystemAllocator system;
    NetJobWorkers workers(4);
    for (uint32 mode = 0; mode < Modes; ++mode) {
        Writer server(system);
        Reader client;
        NetConnectionBed bed;
        NetConnectionBedDesc desc;
        desc.clientCount = ClientCount;
        desc.conditions.delayMs = 100.0F;
        REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
        server.endpoint = &bed.Server();
        SetMode(bed.Server().Jobs(), mode, workers);
        REQUIRE(bed.RunUntil([&]() noexcept { return IsEveryoneOpen(bed); }, 6 * TicksPerSecond));
        server.isWriting = true;
        bed.Run(TicksPerSecond);
        NetConnection* closing = bed.Server().FindConnection(2);
        NetConnection* exhausted = bed.Server().FindConnection(4);
        NetConnection* broken = bed.Server().FindConnection(5);
        REQUIRE((closing != nullptr && exhausted != nullptr && broken != nullptr));
        closing->Close(NetCloseReason::Kicked);
        bed.Run(2);
        CHECK(closing->State() == NetConnectionState::Closing);
        // 번호를 끝으로 옮긴 뒤 ACK를 받으면 큰 번호로 풀린다. 받은 뒤, 보내기 바로 앞에 옮긴다.
        REQUIRE(bed.Server().Receive(bed.Tick()));
        detail::NetConnectionTestAccess::UseUpNumbers(*exhausted);
        detail::NetConnectionTestAccess::BreakSealing(*broken);
        // 보내지 못한 메시지가 있어야 CloseAfterMessages가 미룬다.
        const uint8 message[] = {1, 2, 3};
        REQUIRE(broken->TrySendMessage(Span<const uint8>(message)));
        server.isNoting = true;
        server.closesOthersAt = 2;
        REQUIRE(bed.Server().Send(bed.Tick()));
        server.isNoting = false;

        // 그 송신에서 온 것만 본다. 끝난 셋의 것은 붙어 있고 알림이 언제나 맨 뒤다.
        const uint32 order[] = {2, 4, 5};
        usize at = 0;
        for (const uint32 id : order) {
            usize lostCount = 0;
            while (at < server.notices.Size() &&
                   server.notices[at] == NoticeRow{id, Notice::Lost}) {
                ++at;
                ++lostCount;
            }

            CHECK(lostCount != 0);
            REQUIRE(at < server.notices.Size());
            CHECK((server.notices[at++] == NoticeRow{id, Notice::Closed}));
            if (id == 2) {
                REQUIRE(at < server.notices.Size());
                CHECK((server.notices[at++] == NoticeRow{7, Notice::Closing}));
            }

            CHECK((server.closed[id] == 1 && server.fates[id] == server.written[id]));
            CHECK(bed.Server().FindConnection(id) == nullptr);
        }

        // 모두 끝난 뒤에 한 번 불린다.
        REQUIRE(at < server.notices.Size());
        CHECK((server.notices[at++] == NoticeRow{0, Notice::Written}));
        CHECK(at == server.notices.Size());
        CHECK((server.reasons[2] == NetCloseReason::Kicked &&
               server.reasons[4] == NetCloseReason::InternalError &&
               server.reasons[5] == NetCloseReason::InternalError));
        CHECK(bed.Server().ConnectionCount() == ClientCount - 3);

        // 콜백에서 닫은 것은 Close를 세 번 보내고 끝난다. 나머지는 그대로 이어진다.
        const uint32 frames = client.frames;
        bed.Run(TicksPerSecond);
        CHECK((server.closed[7] == 1 && server.reasons[7] == NetCloseReason::Kicked));
        CHECK(server.fates[7] == server.written[7]);
        CHECK((bed.Server().ConnectionCount() == ClientCount - 4 && client.frames > frames));
    }
}

// 침묵으로 끝나는 연결은 그 송신에서 아무것도 만들지 않고, 남은 것의 결말을 모두 듣는다.
TEST(NetConnectionJobs_SilentConnectionsStopWritingBeforeTheyFinish) {
    SystemAllocator system;
    Writer server(system);
    Reader client;
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.clientCount = ClientCount;
    REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
    REQUIRE(bed.RunUntil([&]() noexcept { return IsEveryoneOpen(bed); }, 6 * TicksPerSecond));
    server.isWriting = true;
    bed.Run(TicksPerSecond);
    // 받지 않고 보내기만 한다. 침묵은 받은 뒤의 첫 갱신부터 재고, 그다음 갱신에서 더한다.
    for (uint32 turn = 0; turn < 2; ++turn) {
        bed.Network().Advance(2 * Millisecond);
        CHECK(bed.Server().Send(bed.Tick()));
    }

    REQUIRE(server.closed[3] == 0);
    bed.Server().FindConnection(3)->SetTimeout(1);
    const uint32 written = server.written[3];
    bed.Network().Advance(2 * Millisecond);
    CHECK(bed.Server().Send(bed.Tick()));
    CHECK((server.closed[3] == 1 && server.reasons[3] == NetCloseReason::Timeout));
    CHECK((server.written[3] == written && server.fates[3] == written));
    CHECK((server.written[2] > written && server.closed[2] == 0));
}

// 보낸 때는 모든 연결의 패킷을 만든 뒤, 소켓에 내기 바로 앞이다. 만드는 시간이 왕복 시간에 섞이지
// 않는다.
TEST(NetConnectionJobs_PacketsAreStampedWhenTheyLeave) {
    SystemAllocator system;
    Writer server(system);
    Reader client;
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.clientCount = ClientCount;
    desc.tickRate = 10;
    REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
    REQUIRE(bed.RunUntil([&]() noexcept { return IsEveryoneOpen(bed); }, 6 * TicksPerSecond));
    server.isWriting = true;
    server.clock = &bed.Network();
    bed.Step();
    server.isWriting = false;
    bed.Run(5);
    CHECK((server.isStampedLate && server.fates[1] == 3 && server.fates[ClientCount] == 3));
}

#if ROCKS_WITH_NET_CAPTURE
// 도는 순서와 스레드가 달라도 연결마다 같은 패킷이 나가고, 통계와 이벤트의 이력과 알림의 순서도
// 같다.
TEST(NetConnectionJobs_EveryModeSendsTheSamePackets) {
    SystemAllocator system;
    Array<uint8> expected[MostConnections] = {
        Array<uint8>(system), Array<uint8>(system), Array<uint8>(system),
        Array<uint8>(system), Array<uint8>(system), Array<uint8>(system),
        Array<uint8>(system), Array<uint8>(system), Array<uint8>(system)};
    NetJobWorkers workers(4);
    uint64 digests[Modes] = {};
    Array<NoticeRow> notices(system);
    for (uint32 mode = 0; mode < Modes; ++mode) {
        Writer server(system);
        Reader client;
        NetConnectionBed bed;
        NetConnectionBedDesc desc;
        desc.clientCount = ClientCount;
        desc.seed = 21;
        desc.connection.captureBytes = 256 << 10;
#if ROCKS_WITH_NET_SIMULATION
        desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Mobile);
#endif
        REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
        SetMode(bed.Server().Jobs(), mode, workers);
        const uint64 originNs = bed.NowNs();
        server.isNoting = true;
        server.notesAll = true;
        REQUIRE(bed.RunUntil([&]() noexcept { return IsEveryoneOpen(bed); }, 6 * TicksPerSecond));
        server.isWriting = true;
        for (uint32 step = 0; step < 5; ++step) {
            bed.Server().ForEachConnection([](NetConnection& connection) noexcept {
                const uint8 message[300] = {static_cast<uint8>(connection.Id())};
                CHECK(connection.TrySendMessage(Span<const uint8>(message)));
            });
            bed.Run(TicksPerSecond / 2);
        }

        uint64& digest = digests[mode];
        digest = DigestStats(bed.Server().LaneStats(), 1);
        bed.Server().ForEachConnection([&](NetConnection& connection) noexcept {
            digest = DigestStats(connection.Stats(), digest);
            CHECK(connection.Events().Count() != 0);
            digest = DigestEvents(connection.Events(), originNs, digest);
            Array<uint8> sent(system);
            const NetCaptureRing& ring = connection.Capture();
            for (uint32 index = 0; index < ring.Count(); ++index) {
                const NetCapturedPacket packet = ring.At(index);
                if (packet.direction == NetCaptureDirection::Sent) {
                    for (const uint8 value : packet.body) {
                        CHECK(sent.TryPushBack(value));
                    }
                }
            }

            Array<uint8>& kept = expected[connection.Id()];
            if (mode == 0) {
                kept = Move(sent);
                CHECK(kept.Size() > 1000);
                return;
            }

            CHECK(sent.Size() == kept.Size());
            CHECK(
                (sent.Size() == kept.Size() && memcmp(sent.Data(), kept.Data(), sent.Size()) == 0));
        });
        CHECK(digest == digests[0]);
        if (mode == 0) {
            notices = Move(server.notices);
            CHECK(notices.Size() > 300);
            continue;
        }

        REQUIRE(server.notices.Size() == notices.Size());
        for (usize index = 0; index < notices.Size(); ++index) {
            CHECK(server.notices[index] == notices[index]);
        }
    }
}
#endif

TEST(NetConnectionJobs_ForbiddenCallsAreFatal) {
    CheckFatal("close", "NetConnection::Close was called while packets are written");
    CheckFatal("message", "NetConnection::TrySendMessage was called while packets are written");
    CheckFatal("later", "NetConnection::CloseAfterMessages was called while packets are written");
    CheckFatal("rate", "NetConnection::SetMaxSendRate was called while packets are written");
    CheckFatal("raw", "NetEndpoint was asked to send while packets are written");
    CheckFatal("receive", "NetEndpoint was asked to receive while packets are written");
    CheckFatal("send", "NetEndpoint::Send was called while packets are written");
    CheckFatal("connect", "NetEndpoint was asked to connect while packets are written");
    CheckFatal("rebind", "NetEndpoint was asked to rebind while packets are written");
    CheckFatal("pause", "NetEndpoint was asked to pause while packets are written");
    CheckFatal("resume", "NetEndpoint was asked to resume while packets are written");
    CheckFatal("worker", "another worker");
    CheckFatal("nested", "NetJobRunner::Run was called from the body of another run");
}

} // namespace net_connection_job_tests_file
} // namespace rocks::net::test
