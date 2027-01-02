#include "../Private/NetSendOrder.h"
#include "NetReplicationTestSupport.h"

#include <NetBase/NetJobRunner.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <Base/InitializerList.h>
#include <string.h>

// 복제가 부른 코드에서 그 복제를 다시 바꾸면 Fatal로 끝나는지 자식 프로세스로
// 확인한다(Docs/Design/GameNetworking 6.17절). 읽던 레코드와 대기열이 조용히 깨지는 일을 막는다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test {
namespace net_replication_fatal_tests_file {

using namespace reflection_fixture;

// 끝까지 갔다. 시험이 준비하다 실패하면 0으로 끝난다.
constexpr int ProbeFinished = 3;
constexpr usize WholePacket = NetMaxBodyBytes;

// 다시 들어가서 부르는 함수다.
enum class Inner : uint8 {
    ReadState,
    ReadMessage,
    ApplyPending,
    Clear,
    RequestPlace,
    Destructor,
    ReadRecord,   // 다른 연결의 상태를 읽는다
    ReadInterest, // 연결의 거리 판정을 읽는다
    Judge,        // 다른 worker의 번호로 판정한다
    Write,        // 다른 worker의 번호로 쓴다
    WriteAgain,   // 두 작업이 한 연결을 쓴다
    AddMore,      // 보내는 순서에 예약한 것보다 많이 넣는다
    Look,         // 읽는 함수는 불러도 된다
};

// 들어가 있던 함수다. 필드 통지는 frame을 다 쓴 뒤에 오지만 그때도 아직 안이다.
enum class Outer : uint8 {
    ReadState,
    ReadMessage,
    ApplyPending,
    Clear,
    Notice,
    Send,  // 권한 쪽의 NetMessageSender
    Group, // 부른 쪽이 연 Registry의 통지 묶음
    Allow, // NetFilter
    Weigh, // NetPrioritizer
    Job,   // NetJobRunner의 작업
};

struct Probe {
    const char* mode;
    Outer outer;
    Inner inner;
};

constexpr Probe Probes[] = {
    {"net-replication-read-in-read", Outer::ReadState, Inner::ReadState},
    {"net-replication-message-in-read", Outer::ReadState, Inner::ReadMessage},
    {"net-replication-apply-in-read", Outer::ReadState, Inner::ApplyPending},
    {"net-replication-clear-in-read", Outer::ReadState, Inner::Clear},
    {"net-replication-place-in-read", Outer::ReadState, Inner::RequestPlace},
    {"net-replication-destroy-in-read", Outer::ReadState, Inner::Destructor},
    {"net-replication-look-in-read", Outer::ReadState, Inner::Look},
    {"net-replication-apply-in-message", Outer::ReadMessage, Inner::ApplyPending},
    {"net-replication-look-in-message", Outer::ReadMessage, Inner::Look},
    {"net-replication-apply-in-apply", Outer::ApplyPending, Inner::ApplyPending},
    {"net-replication-place-in-apply", Outer::ApplyPending, Inner::RequestPlace},
    {"net-replication-look-in-apply", Outer::ApplyPending, Inner::Look},
    {"net-replication-apply-in-clear", Outer::Clear, Inner::ApplyPending},
    {"net-replication-look-in-clear", Outer::Clear, Inner::Look},
    {"net-replication-apply-in-notice", Outer::Notice, Inner::ApplyPending},
    {"net-replication-look-in-notice", Outer::Notice, Inner::Look},
    {"net-replication-remove-in-send", Outer::Send, Inner::Clear},
    {"net-replication-look-in-send", Outer::Send, Inner::Look},
    {"net-replication-remove-in-filter", Outer::Allow, Inner::Clear},
    {"net-replication-interest-in-filter", Outer::Allow, Inner::RequestPlace},
    {"net-replication-record-in-filter", Outer::Allow, Inner::ReadRecord},
    {"net-replication-judged-in-filter", Outer::Allow, Inner::ReadInterest},
    {"net-replication-look-in-filter", Outer::Allow, Inner::Look},
    {"net-replication-remove-in-weigh", Outer::Weigh, Inner::Clear},
    {"net-replication-interest-in-weigh", Outer::Weigh, Inner::RequestPlace},
    {"net-replication-record-in-weigh", Outer::Weigh, Inner::ReadRecord},
    {"net-replication-look-in-weigh", Outer::Weigh, Inner::Look},
    {"net-replication-remove-in-job", Outer::Job, Inner::Clear},
    {"net-replication-interest-in-job", Outer::Job, Inner::RequestPlace},
    {"net-replication-judge-as-another", Outer::Job, Inner::Judge},
    {"net-replication-write-as-another", Outer::Job, Inner::Write},
    {"net-replication-write-twice", Outer::Job, Inner::WriteAgain},
    {"net-replication-order-too-many", Outer::Job, Inner::AddMore},
    {"net-replication-look-in-job", Outer::Job, Inner::Look},
    {"net-replication-read-in-group", Outer::Group, Inner::ReadState},
    {"net-replication-message-in-group", Outer::Group, Inner::ReadMessage},
    {"net-replication-apply-in-group", Outer::Group, Inner::ApplyPending},
    {"net-replication-clear-in-group", Outer::Group, Inner::Clear},
    {"net-replication-look-in-group", Outer::Group, Inner::Look},
};

struct Reentry {
    UniquePtr<ClientSide> client;
    Inner inner = Inner::Look;
    bool looked = false;
    TestPacket packet;

    void Enter() noexcept {
        NetClientReplication& replication = client->replication;
        const NetValueContext context = client->context;
        switch (inner) {
        case Inner::ReadState:
            (void)ReadPacket(*client, packet.Body());
            break;
        case Inner::ReadMessage:
            (void)replication.ReadMessage(packet.Body(), context);
            break;
        case Inner::ApplyPending:
            (void)replication.ApplyPending(context, 0);
            break;
        case Inner::Clear:
            replication.Clear(context);
            break;
        case Inner::RequestPlace:
            replication.RequestPlace(NetObjectId{});
            break;
        case Inner::Destructor:
            client.Reset();
            break;
        case Inner::ReadRecord:
        case Inner::ReadInterest:
        case Inner::Judge:
        case Inner::Write:
        case Inner::WriteAgain:
        case Inner::AddMore:
            break; // 권한 쪽에만 있다
        case Inner::Look:
            looked = replication.ObjectCount() != 0;
            break;
        }
    }
};

// 보내는 동안 연결을 뺀다.
class RemovingSender final : public NetMessageSender {
public:
    RemovingSender(ServerSide& server, uint32 connection, bool removes) noexcept
        : server_(server), connection_(connection), removes_(removes) {
    }

    Result<uint32> TrySendMessage(Span<const uint8>, const NetMessageOptions&) noexcept override {
        looked = server_.replication.ObjectCount() != 0;
        if (removes_) {
            server_.replication.RemoveConnection(connection_);
        }

        return Result<uint32>::Success(1);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return NetMessageRoom{.now = NetMaxReliableMessageBytes,
                              .largest = NetMaxReliableMessageBytes};
    }

    bool looked = false;

private:
    ServerSide& server_;
    uint32 connection_;
    bool removes_;
};

// 묻는 동안 복제를 바꾼다.
class ChangingRule final : public NetFilter, public NetPrioritizer {
public:
    // readsOwn이면 Look이 connection의 상태도 읽는다. 그 연결을 맡은 작업 안에서만 읽어도 된다.
    ChangingRule(ServerSide& server, uint32 connection, Inner inner, bool readsOwn) noexcept
        : server_(server), connection_(connection), inner_(inner), readsOwn_(readsOwn) {
    }

    bool Allows(const NetFilterConnection&, const NetFilterObject&) const noexcept override {
        Enter();
        return true;
    }

    double Weigh(const NetFilterConnection&, const NetPriorityObject&) const noexcept override {
        Enter();
        return 1.0;
    }

    mutable bool looked = false;

private:
    void Enter() const noexcept {
        looked = server_.replication.ObjectCount() != 0 && server_.replication.IsSending();
        if (inner_ == Inner::Clear) {
            server_.replication.RemoveConnection(connection_);
        } else if (inner_ == Inner::RequestPlace) {
            server_.replication.Interest().ForceFull(connection_);
        } else if (inner_ == Inner::ReadRecord) {
            (void)server_.replication.RecordState(connection_ + 1, server_.replication.IdAt(1));
        } else if (inner_ == Inner::ReadInterest) {
            const NetServerReplication& replication = server_.replication;
            (void)replication.Interest().IsNear(connection_, 1);
        } else if (readsOwn_) {
            const NetServerReplication& replication = server_.replication;
            (void)replication.LinkCounts(connection_);
            (void)replication.IsSettled(connection_);
            (void)replication.RecordState(connection_, replication.IdAt(1));
        }
    }

    ServerSide& server_;
    uint32 connection_;
    Inner inner_;
    bool readsOwn_;
};

// Fatal이 나면 돌아오지 않는다.
void EnterTwice(const Probe& probe, int& result) noexcept {
    ReplicationTypes types;
    ServerSide server(types);
    Reentry reentry;
    reentry.inner = probe.inner;
    auto client = UniquePtr<ClientSide>::TryMake(types.allocator, types);
    REQUIRE(client);
    reentry.client = Move(client.Value());
    RegistryHost& host = reentry.client->host;
    auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto links = server.Make<ReplicatedLinks>();
    auto writer = server.Make<ReplicatedWriter>();
    auto big = server.Make<ReplicatedInventory>();
    REQUIRE(server.replication.Register({.root = writer.Handle()}, server.context));
    auto id = server.replication.Register({.root = links.Handle()}, server.context);
    REQUIRE(id);
    server.Pass();
    (void)Deliver(server, *reentry.client, connection.Value(), WholePacket);
    REQUIRE(reentry.client->replication.ObjectCount() == 2);

    host.onCallUser = &reentry;
    const auto enter = [](void* user, HostCall, NetObjectId) noexcept {
        static_cast<Reentry*>(user)->Enter();
    };
    switch (probe.outer) {
    case Outer::ReadState:
        server.replication.Unregister(id.Value());
        server.Pass();
        WritePacket(server, connection.Value(), reentry.packet, WholePacket);
        REQUIRE(reentry.packet.bytes != 0);
        host.onCall = enter;
        (void)ReadPacket(*reentry.client, reentry.packet.Body());
        break;
    case Outer::ReadMessage:
        for (int32 value = 0; value < 900; ++value) {
            REQUIRE(server.Get(big).order.TryPushBack(value));
        }

        REQUIRE(server.replication.Register({.root = big.Handle()}, server.context));
        server.Pass();
        host.onCall = enter;
        (void)Deliver(server, *reentry.client, connection.Value(), WholePacket);
        REQUIRE(server.stats.Total(StatReplLargeRecords) == 1);
        break;
    case Outer::ApplyPending:
        host.spawnError = ErrorCode::Busy;
        REQUIRE(server.replication.Register({.root = big.Handle()}, server.context));
        server.Pass();
        (void)Deliver(server, *reentry.client, connection.Value(), WholePacket);
        host.spawnError = ErrorCode::None;
        host.onCall = enter;
        (void)reentry.client->replication.ApplyPending(reentry.client->context, 0);
        break;
    case Outer::Clear:
        host.onCall = enter;
        reentry.client->replication.Clear(reentry.client->context);
        break;
    case Outer::Notice: {
        auto subscribed = reentry.client->registry.TrySubscribeAll(
            host.access, reentry.client->replication.Find(id.Value()),
            FieldChangeDelegate::CreateLambda(
                [&reentry](ObjectHandle, Guid) noexcept { reentry.Enter(); }));
        REQUIRE(subscribed);
        {
            auto held = server.registry.Resolve<ReplicatedLinks>(server.access, links.Handle());
            REQUIRE(held);
            REQUIRE(server.registry.AddReference(server.access, links.Handle(),
                                                 server.Get(links).members, writer.Handle()));
        }

        server.Pass();
        (void)Deliver(server, *reentry.client, connection.Value(), WholePacket);
        break;
    }
    case Outer::Group: {
        server.replication.Unregister(id.Value());
        server.Pass();
        WritePacket(server, connection.Value(), reentry.packet, WholePacket);
        REQUIRE(reentry.packet.bytes != 0);
        auto group = reentry.client->registry.BeginNotifyGroup(host.access);
        REQUIRE(group);
        reentry.Enter();
        group.Value().End();
        break;
    }
    case Outer::Send: {
        for (int32 value = 0; value < 900; ++value) {
            REQUIRE(server.Get(big).order.TryPushBack(value));
        }

        REQUIRE(server.replication.Register({.root = big.Handle()}, server.context));
        server.Pass();
        WritePacket(server, connection.Value(), reentry.packet, WholePacket);
        RemovingSender sender(server, connection.Value(), probe.inner != Inner::Look);
        (void)server.replication.SendLargeRecords(connection.Value(), sender, server.context);
        reentry.looked = sender.looked;
        break;
    }
    case Outer::Allow:
    case Outer::Weigh: {
        const ChangingRule rule(server, connection.Value(), probe.inner, true);
        auto name = server.registry.Names()->TryIntern("Rule");
        REQUIRE(name);
        const bool isFilter = probe.outer == Outer::Allow;
        if (isFilter) {
            REQUIRE(server.replication.AddFilter(name.Value(), rule));
        } else {
            server.replication.SetPrioritizer(&rule);
        }

        auto made = server.replication.Register(
            {.root = big.Handle(),
             .filter = isFilter ? NetObjectFilter::Custom : NetObjectFilter::Always,
             .custom = {.name = name.Value()}},
            server.context);
        REQUIRE(made);
        server.replication.NotePlace(made.Value(), nullptr, false);
        if (probe.inner == Inner::ReadRecord) {
            REQUIRE(server.replication.AddConnection(0));
        }

        server.Pass();
        REQUIRE(server.replication.TryReserveWriters(1));
        NetJobRunner jobs;
        jobs.Run(1, [&](usize, uint32 worker) noexcept {
            WritePacketAs(server, worker, connection.Value(), reentry.packet, WholePacket);
        });
        reentry.looked = rule.looked && !server.replication.IsSending();
        server.replication.SetPrioritizer(nullptr);
        server.replication.RemoveFilter(name.Value());
        break;
    }
    case Outer::Job: {
        // 연결을 쓰는 작업이 부르는 게임 코드(NetPrioritizer)도 이 규칙을 따른다.
        const ChangingRule rule(server, connection.Value(), probe.inner, false);
        REQUIRE(server.replication.TryReserveWriters(1));
        NetJobRunner jobs;
        if (probe.inner == Inner::Judge) {
            class Open final : public NetInterestGates {
            public:
                bool IsOpen(uint32, uint32) const noexcept override {
                    return true;
                }

                bool HasCells(uint32, uint32, bool) const noexcept override {
                    return true;
                }
            };

            const Open gates;
            NetInterest interest;
            REQUIRE((interest.TryCover(2) && interest.TryAddConnection(1) &&
                     interest.TryReserveJudges(2)));
            jobs.Run(
                1, [&](usize, uint32 worker) noexcept { interest.JudgeOne(1, worker + 1, gates); });
        } else if (probe.inner == Inner::Write || probe.inner == Inner::WriteAgain) {
            const bool isTwice = probe.inner == Inner::WriteAgain;
            REQUIRE(server.replication.TryReserveWriters(2));
            jobs.Run(isTwice ? 2 : 1, [&](usize, uint32 worker) noexcept {
                WritePacketAs(server, isTwice ? worker : worker + 1, connection.Value(),
                              reentry.packet, WholePacket);
            });
        }

        if (probe.inner == Inner::AddMore) {
            NetSendQueue queue;
            REQUIRE(queue.TryReserve(1));
            // 잡은 자리는 청한 것보다 많을 수 있다.
            constexpr uint32 Many = 1000;
            queue.Start(Many, 1);
            for (uint32 index = 0; index < Many; ++index) {
                queue.Add(index, 1.0);
            }
        }

        jobs.SetElsewhere();
        jobs.Run(1, [&](usize, uint32) noexcept {
            (void)rule.Weigh(NetFilterConnection{}, NetPriorityObject{});
        });
        reentry.looked = rule.looked && !server.replication.IsSending();
        break;
    }
    }

    host.onCall = nullptr;
    result = reentry.looked ? ProbeFinished : 0;
}

int ReentryProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    for (int argument = 0; argument < argc; ++argument) {
        for (const Probe& probe : Probes) {
            if (strcmp(argv[argument], probe.mode) == 0) {
                int result = 0;
                EnterTwice(probe, result);
                return result;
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

TEST(NetReplication_ChangingItFromItsOwnCallsIsFatal) {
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
        const char* message = "NetClientReplication was changed from a function that it called";
        if (probe.outer == Outer::Send || probe.outer == Outer::Allow ||
            probe.outer == Outer::Weigh || probe.outer == Outer::Job) {
            message = "NetServerReplication was changed from a NetMessageSender";
        } else if (probe.outer == Outer::Group) {
            message = "NetClientReplication was changed inside a NotifyGroup";
        }

        switch (probe.inner) {
        case Inner::ReadRecord:
            message = "The state of another connection was read from a NetFilter";
            break;
        case Inner::ReadInterest:
            message = "NetServerReplication::Interest was read from a NetFilter";
            break;
        case Inner::Judge:
            message = "NetInterest::JudgeOne was given the number of another worker";
            break;
        case Inner::Write:
            message = "NetServerReplication::WriteStateAs was given the number of another worker";
            break;
        case Inner::WriteAgain:
            message = "Two jobs of one send wrote the state of the same connection";
            break;
        case Inner::AddMore:
            message = "NetSendQueue was given more objects than were reserved";
            break;
        default:
            break;
        }

        const bool reported = strstr(error, message) != nullptr;
        const bool allowed = probe.inner == Inner::Look;
        CHECK((finished == allowed && reported == !allowed));
    }
}

} // namespace net_replication_fatal_tests_file
} // namespace rocks::net::test
