#include "NetReplicationTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Traits.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetReplication/NetDeepConst.h>
#include <NetReplication/NetFilter.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// 여러 연결의 상태를 작업으로 나눠 쓰는 시험이다(Docs/Design/GameNetworking 7.35절). 전체의 무작위
// 시험은 NetServerWholeRandomTests.cpp에 있다.
namespace rocks::net::test {
namespace net_server_job_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr usize WholePacket = 1200;
constexpr uint32 Clients = 5;

// const로 받은 작업은 가리키는 것도 고칠 수 없다.
using Owned = NetDeepConst<int32>;
using Borrowed = NetDeepConst<int32, int32*>;
static_assert(IsSameV<decltype(DeclVal<const Owned&>().Get()), const int32*>);
static_assert(IsSameV<decltype(*DeclVal<const Owned&>()), const int32&>);
static_assert(IsSameV<decltype(DeclVal<const Owned&>().operator->()), const int32*>);
static_assert(IsSameV<decltype(DeclVal<Owned&>().Get()), int32*>);
static_assert(IsSameV<decltype(DeclVal<const Borrowed&>().Get()), const int32*>);
static_assert(IsSameV<decltype(*DeclVal<const Borrowed&>()), const int32&>);
static_assert(IsSameV<decltype(DeclVal<Borrowed&>().operator->()), int32*>);

// 0은 번호 순이고, 1과 2는 섞은 순서, 3은 다른 스레드, 4는 worker 넷이다.
constexpr uint32 Modes = 5;

void SetMode(NetJobRunner& jobs, uint32 mode, NetJobWorkers& workers) noexcept {
    jobs.SetWorkers(&workers.scheduler);
    if (mode == 1 || mode == 2) {
        jobs.SetShuffled(mode * 7'919, mode * 2);
    } else if (mode == 3) {
        jobs.SetElsewhere();
    } else if (mode == 4) {
        jobs.SetParallel();
    } else {
        jobs.SetSerial();
    }
}

// 서버 하나와 접속자 여럿이다. 이름 하나를 갖는 객체 Count개를 모두가 받는다.
struct JobRig {
    explicit JobRig(uint32 mode, const NetServerReplicationDesc& desc = {}, uint32 count = 12,
                    uint32 clients = Clients) noexcept
        : server(types, desc), roots(types.allocator), ids(types.allocator), clientCount(clients) {
        SetMode(jobs, mode, workers);
        for (uint32 at = 0; at < clients; ++at) {
            Join(at);
        }

        for (uint32 at = 0; at < count; ++at) {
            auto root = server.Make<ReplicatedReferences>();
            auto id = server.replication.Register({.root = root.Handle()}, server.context);
            REQUIRE((id && ids.TryPushBack(id.Value()) && roots.TryPushBack(Move(root))));
        }
    }

    void Join(uint32 at) noexcept {
        auto made = UniquePtr<ClientSide>::TryMake(types.allocator, types);
        auto connection = server.replication.AddConnection(0);
        REQUIRE((made && connection));
        clients[at] = Move(made.Value());
        connections[at] = connection.Value();
    }

    void Entitle(usize at, StringView title) noexcept {
        auto name = types.names.TryIntern(title);
        REQUIRE(name);
        server.Get(roots[at]).title = name.Value();
        server.Mark(roots[at].Handle(), "title");
    }

    // 모두에게 패킷 하나씩 쓴다. 자리가 없으면 거짓이다.
    bool Write(usize capacity = WholePacket) noexcept {
        if (!server.replication.TryReserveWriters(jobs.WorkerCount())) {
            return false;
        }

        jobs.Run(clientCount, [&](usize at, uint32 worker) noexcept {
            WritePacketAs(server, worker, connections[at], packets[at], capacity);
        });
        server.replication.FinishWrites(&server.stats);
        return true;
    }

    // Write가 쓴 것을 이 접속자가 받거나 잃는다.
    void Settle(uint32 at, bool isDelivered) noexcept {
        if (packets[at].bytes == 0) {
            return;
        }

        if (isDelivered) {
            CHECK(ReadPacket(*clients[at], packets[at].Body()) == ErrorCode::None);
        }

        Resolve(server, connections[at], packets[at], isDelivered);
    }

    bool HasTitle(uint32 client, usize at) noexcept {
        const ReplicatedReferences* copy = clients[client]->Get<ReplicatedReferences>(ids[at]);
        return copy != nullptr && copy->title == server.Get(roots[at]).title;
    }

    ReplicationTypes types;
    ServerSide server;
    NetJobWorkers workers{4};
    NetJobRunner jobs;
    UniquePtr<ClientSide> clients[Clients];
    uint32 connections[Clients] = {};
    TestPacket packets[Clients];
    Array<RootRef<ReplicatedReferences>> roots;
    Array<NetObjectId> ids;
    uint32 clientCount;
};

// 처음 쓰는 이름 하나를 수백 객체가 가리켜도 내용은 패킷마다 한 번이고, 그 번호를 아는 것은
// 연결마다 따로다.
TEST(NetServerJobs_ASharedNameIsDefinedOncePerPacket) {
    constexpr uint32 Count = 300;
    constexpr StringView Title = "A name of forty bytes, more than a token";
    for (uint32 mode = 0; mode < Modes; ++mode) {
        JobRig rig(mode, {}, Count);
        for (uint32 at = 0; at < Count; ++at) {
            rig.Entitle(at, Title);
        }

        rig.server.Pass();
        REQUIRE(rig.Write());
        uint32 writes = 0;
        for (const TestPacket& packet : rig.packets) {
            CHECK((packet.bytes != 0 && packet.more));
            ++writes;
        }

        const uint64 first = rig.server.stats.Total(StatReplTokenBytes);
        CHECK((first % writes == 0 && first / writes >= Title.ByteCount() &&
               first / writes < Title.ByteCount() * 2));

        // 짝수는 잃었다. 받은 연결에는 번호만 간다.
        for (uint32 at = 0; at < Clients; ++at) {
            rig.Settle(at, at % 2 != 0);
        }

        REQUIRE(rig.Write());
        CHECK(rig.server.stats.Total(StatReplTokenBytes) - first == first / writes * 3);
        for (uint32 pass = 0; pass < 40; ++pass) {
            for (uint32 at = 0; at < Clients; ++at) {
                rig.Settle(at, true);
            }

            REQUIRE(rig.Write());
        }

        for (uint32 at = 0; at < Clients; ++at) {
            CHECK(
                (rig.packets[at].bytes == 0 && rig.HasTitle(at, 0) && rig.HasTitle(at, Count - 1)));
        }

        CHECK(rig.server.stats.Total(StatReplTokensFull) == 0);
    }
}

// 번호의 표가 차는 동안과 찬 뒤다. 패킷을 잃고, 접속자가 나갔다 다시 온다.
TEST(NetServerJobs_FullTokenTablesStayTheSameInEveryMode) {
    constexpr uint32 Passes = 60;
    constexpr uint32 Titles = 24;
    uint64 digests[Modes] = {};
    uint64 full[Modes] = {};
    for (uint32 mode = 0; mode < Modes; ++mode) {
        JobRig rig(mode, {.maxTokens = 9});
        RandomStream random(4'217);
        for (uint32 pass = 0; pass < Passes; ++pass) {
            for (uint32 change = 0; change < 3; ++change) {
                // 처음에는 이름 몇 개만 쓴다. 표는 도중에 찬다.
                const uint32 most = pass < 10 ? 4 : Titles;
                char title[] = "Title A, long enough to matter";
                title[6] = static_cast<char>('A' + random.NextUInt32Below(most));
                rig.Entitle(random.NextUInt32Below(static_cast<uint32>(rig.roots.Size())), title);
            }

            if (pass % 13 == 12) {
                const uint32 at = random.NextUInt32Below(Clients);
                rig.server.replication.RemoveConnection(rig.connections[at]);
                rig.Join(at);
            }

            rig.server.Pass();
            REQUIRE(rig.Write(400));
            for (uint32 at = 0; at < Clients; ++at) {
                for (const uint8 byte : rig.packets[at].Body()) {
                    digests[mode] = digests[mode] * 1'099'511'628'211 + byte + 1;
                }

                rig.Settle(at, random.NextUInt32Below(4) != 0);
            }
        }

        for (uint32 pass = 0; pass < 40; ++pass) {
            REQUIRE(rig.Write());
            for (uint32 at = 0; at < Clients; ++at) {
                rig.Settle(at, true);
            }
        }

        for (uint32 client = 0; client < Clients; ++client) {
            for (usize at = 0; at < rig.roots.Size(); ++at) {
                CHECK(rig.HasTitle(client, at));
            }

            CHECK(IsDumpReceived(rig.server, *rig.clients[client], rig.connections[client]));
        }

        full[mode] = rig.server.stats.Total(StatReplTokensFull);
        CHECK(rig.server.stats.Value(StatReplTokens) == 9.0);
        CHECK((full[mode] != 0 && full[mode] == full[0] && digests[mode] == digests[0]));
    }
}

// 고장 난 무게는 어느 작업이 먼저 보았든 같은 객체를 대며 한 번 알린다.
TEST(NetServerJobs_OddWeightsAreReportedInOrder) {
    // 접속자마다 다른 객체의 무게가 고장 났다.
    class Broken final : public NetPrioritizer {
    public:
        double Weigh(const NetFilterConnection& connection,
                     const NetPriorityObject& object) const noexcept override {
            return object.object.filterData == connection.filterData
                       ? platform::PlatformMath::QuietNaN<double>()
                       : object.engineWeight;
        }
    };

    Broken broken;
    SystemAllocator system;
    String texts[Modes] = {String(system), String(system), String(system), String(system),
                           String(system)};
    for (uint32 mode = 0; mode < Modes; ++mode) {
        JobRig rig(mode);
        LogCounter logs(rig.types.allocator, &texts[mode]);
        for (uint32 at = 0; at < Clients; ++at) {
            rig.server.replication.SetFilterData(rig.connections[at], at + 1);
        }

        for (uint32 at = 0; at < Clients; ++at) {
            // 뒤의 접속자일수록 앞의 객체다.
            CHECK(rig.server.replication.SetObjectFilterData(rig.ids[at], Clients - at));
        }

        rig.server.replication.SetPrioritizer(&broken);
        for (uint32 pass = 0; pass < 3; ++pass) {
            for (usize at = 0; at < rig.roots.Size(); ++at) {
                rig.Entitle(at, pass % 2 == 0 ? "Even" : "Odd");
            }

            rig.server.Pass();
            REQUIRE(rig.Write());
            for (uint32 at = 0; at < Clients; ++at) {
                rig.Settle(at, true);
            }
        }

        rig.server.replication.SetPrioritizer(nullptr);
        CHECK((logs.errors == 1 && texts[mode].View() == texts[0].View()));
        // 첫 접속자의 것이다.
        StringBuilder<64> object(system);
        CHECK(object.TryAppendFormat("object {} of ", rig.ids[Clients - 1].Index()));
        CHECK(texts[mode].View().Contains(object.View()));
    }
}

// 작업마다의 자리를 잡지 못하면 아무것도 바뀌지 않고, 다음에 이어 잡는다. 잡은 뒤에는 어느 자리로
// 써도 같다.
TEST(NetServerJobs_WritersAreReservedBeforeTheJobs) {
    TestPacket expected;
    {
        JobRig rig(0);
        for (usize at = 0; at < rig.roots.Size(); ++at) {
            rig.Entitle(at, "Title");
        }

        rig.server.Pass();
        WritePacket(rig.server, rig.connections[0], expected, WholePacket);
    }

    uint32 failures = 0;
    bool hasFailed = true;
    for (uint64 attempt = 1; hasFailed; ++attempt) {
        REQUIRE(attempt < 200);
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        JobRig rig(0, {}, 0);
        failing.FailOnAttempt(attempt);
        const auto reserved = rig.server.replication.TryReserveWriters(4);
        hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(reserved.IsOk() == !hasFailed);
        CHECK((reserved || reserved.Error() == ErrorCode::OutOfMemory));
        failures += hasFailed ? 1 : 0;
        REQUIRE(rig.server.replication.TryReserveWriters(4));
        CHECK(rig.server.replication.TryReserveWriters(2)); // 줄이지 않는다

        // 자리를 잡은 뒤에 늘어난 객체와 접속자도 모든 자리로 쓸 수 있다.
        for (uint32 at = 0; at < 12; ++at) {
            auto root = rig.server.Make<ReplicatedReferences>();
            auto id = rig.server.replication.Register({.root = root.Handle()}, rig.server.context);
            REQUIRE((id && rig.ids.TryPushBack(id.Value()) && rig.roots.TryPushBack(Move(root))));
            rig.Entitle(at, "Title");
        }

        rig.server.Pass();
        rig.server.takesNotes = false; // 쪽지는 메모리를 쓴다
        failing.FailFromAttempt(1);
        for (uint32 worker = 0; worker < 4; ++worker) {
            WritePacketAs(rig.server, worker, rig.connections[worker], rig.packets[worker],
                          WholePacket);
        }

        const uint64 allocations = failing.Attempts();
        failing.DisableFailure();
        rig.server.replication.FinishWrites(&rig.server.stats);
        CHECK(allocations == 0);
        for (uint32 worker = 0; worker < 4; ++worker) {
            const Span<const uint8> body = rig.packets[worker].Body();
            CHECK((body.Size() == expected.bytes &&
                   memcmp(body.Data(), expected.body, body.Size()) == 0));
        }
    }

    CHECK(failures > 10);
}

// worker마다의 자리를 잡지 못한 패스는 부른 스레드가 모두 판정한다. 잡은 뒤에는 할당하지 않는다.
TEST(NetServerJobs_JudgingWithoutMemoryStaysOnTheCaller) {
    // 접속자와 객체의 값에 따라 답하고, 부른 스레드를 센다.
    class Watcher final : public NetFilter {
    public:
        bool Allows(const NetFilterConnection& connection,
                    const NetFilterObject& object) const noexcept override {
            platform::AtomicFetchAdd(&calls, 1u);
            platform::AtomicFetchAdd(&away, platform::CurrentThreadId() == home_ ? 0u : 1u);
            return (connection.filterData + object.filterData) % 3 != 0;
        }

        mutable uint32 calls = 0;
        mutable uint32 away = 0;

    private:
        uint64 home_ = platform::CurrentThreadId();
    };

    constexpr uint32 Count = 12;
    uint32 failures = 0;
    uint32 mode = 0;
    for (uint64 attempt = 1; mode < Modes; ++attempt) {
        REQUIRE(attempt < 100);
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        const Watcher watcher;
        JobRig rig(mode, {}, Count);
        NetServerReplication& server = rig.server.replication;
        auto name = rig.types.names.TryIntern("Watcher");
        REQUIRE((name && server.AddFilter(name.Value(), watcher)));
        for (uint32 at = 0; at < Count; ++at) {
            REQUIRE(server.SetFilter(rig.ids[at], NetObjectFilter::Custom, false, name.Value()));
            CHECK(server.SetObjectFilterData(rig.ids[at], at));
            const Vec3d place{};
            server.NotePlace(rig.ids[at], &place, false); // 자리를 알기 앞에는 묻지 않는다
        }

        for (uint32 at = 0; at < Clients; ++at) {
            server.SetFilterData(rig.connections[at], at);
        }

        rig.server.Pass();
        rig.server.Pass();
        CHECK(watcher.away == 0);
        const auto judge = [&]() noexcept {
            watcher.calls = 0;
            watcher.away = 0;
            rig.server.Judge();
            bool isRight = watcher.calls == Clients * Count;
            for (uint32 client = 0; client < Clients; ++client) {
                isRight = isRight && !server.HasFailed(rig.connections[client]);
                for (uint32 at = 0; at < Count; ++at) {
                    const bool isIn = server.RecordState(rig.connections[client], rig.ids[at]) !=
                                      NetRecordState::None;
                    isRight = isRight && isIn == ((client + at) % 3 != 0);
                }
            }

            return isRight;
        };
        rig.server.judges = &rig.jobs;
        const bool needsMemory = rig.jobs.WorkerCount() > 1;
        // 관심의 자리만 잡고 필터의 자리를 잡지 못한 때도 있다.
        failing.FailOnAttempt(attempt);
        CHECK(judge());
        CHECK((failing.Attempts() != 0) == needsMemory);
        const bool hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(!hasFailed || watcher.away == 0);
        CHECK(hasFailed || mode != 3 || watcher.away == watcher.calls);
        failures += hasFailed ? 1 : 0;

        CHECK(judge());
        failing.FailFromAttempt(1);
        for (uint32 pass = 0; pass < 20; ++pass) {
            CHECK(judge());
        }

        CHECK(failing.Attempts() == 0);
        failing.DisableFailure();
        server.RemoveFilter(name.Value());
        if (!hasFailed) {
            ++mode;
            attempt = 0;
        }
    }

    CHECK(failures > 10);
}

// 바뀐 것을 연결에 알리는 일은 연결마다 한 작업이다. 할당하지 않고, 어느 방식이든 모두에게 간다.
TEST(NetServerJobs_ChangesReachEveryConnection) {
    constexpr uint32 Count = 150; // bitmap의 낱말 셋에 걸친다
    for (uint32 mode = 0; mode < Modes; ++mode) {
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        JobRig rig(mode, {}, Count);
        rig.server.judges = &rig.jobs;
        NetServerReplication& server = rig.server.replication;
        const auto settle = [&]() noexcept {
            for (uint32 turn = 0; turn < 40; ++turn) {
                REQUIRE(rig.Write());
                for (uint32 client = 0; client < Clients; ++client) {
                    rig.Settle(client, true);
                }
            }
        };
        // 이름과 목록의 자리를 미리 잡는다.
        const auto entitle = [&](uint32 pass) noexcept {
            for (uint32 at = pass % 3; at < Count; at += 3) {
                rig.Entitle(at, pass % 2 == 0 ? StringView("Even") : StringView("Odd"));
            }
        };
        for (uint32 pass = 0; pass < 6; ++pass) {
            entitle(pass);
            rig.server.Pass();
            settle();
        }

        for (uint32 pass = 6; pass < 18; ++pass) {
            entitle(pass);
            failing.FailFromAttempt(1);
            rig.server.Pass();
            CHECK(failing.Attempts() == 0);
            failing.DisableFailure();
            settle();
            bool isHeard = true;
            for (uint32 client = 0; client < Clients; ++client) {
                for (uint32 at = 0; at < Count; ++at) {
                    isHeard = isHeard && rig.HasTitle(client, at);
                }
            }

            CHECK(isHeard);
        }

        // 바뀐 채로 끝내기 시작한 것은 바뀐 목록에 없다. 마지막 값까지 받고 모두에게서 떠난다.
        entitle(18);
        server.StopReplication(rig.ids[0], rig.server.context);
        CHECK(server.RecordState(rig.connections[0], rig.ids[0]) == NetRecordState::Present);
        rig.server.Pass();
        settle();
        for (uint32 client = 0; client < Clients; ++client) {
            CHECK(server.RecordState(rig.connections[client], rig.ids[0]) == NetRecordState::None);
            CHECK((rig.HasTitle(client, 3) && rig.HasTitle(client, 147)));
        }
    }
}

} // namespace net_server_job_tests_file
} // namespace rocks::net::test
