#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Hash/Fnv1a.h>
#include <NetReplication/NetRpcOutbox.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 연결마다의 레코드는 그 연결이 아는 객체에만 자리를 갖는다(Docs/Design/GameNetworking 7.34절).
// 자리가 있든 없든 같은 것을 보내고, 자리를 잡지 못한 연결만 끝난다.
namespace rocks::net::test {
namespace net_sparse_records_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

// 접속할 때 잡아 두는 묶음 하나(page 32개)에 드는 것보다 많다.
constexpr uint32 Count = 320;
constexpr uint32 Clients = 3;

struct Crowd {
    explicit Crowd(ReplicationTypes& types, NetObjectFilter filter) noexcept
        : server(types), roots(types.allocator), ids(types.allocator) {
        for (uint32 at = 0; at < Count; ++at) {
            RootRef<ReplicatedWriter> root = server.Make<ReplicatedWriter>();
            auto id = server.replication.Register({.root = root.Handle(), .filter = filter},
                                                  server.context);
            REQUIRE(id);
            REQUIRE(ids.TryPushBack(id.Value()));
            REQUIRE(roots.TryPushBack(Move(root)));
        }
    }

    NetServerReplication& Server() noexcept {
        return server.replication;
    }

    uint32 Connect() noexcept {
        auto added = Server().AddConnection(0);
        CHECK(added);
        return added ? added.Value() : 0;
    }

    void SetFilter(NetObjectFilter filter) noexcept {
        for (const NetObjectId id : ids) {
            CHECK(Server().SetFilter(id, filter, false));
        }
    }

    // 패스 하나에 보낼 것을 모두 보내고 도착시킨다. 보낸 byte의 해시를 이어 간다.
    void Send(uint32 connection, uint64& digest) noexcept {
        TestPacket packet;
        for (packet.more = true; packet.more;) {
            WritePacket(server, connection, packet, sizeof(packet.body));
            if (packet.bytes == 0) {
                return;
            }

            digest = digest * 31 +
                     Fnv1a64(StringView(reinterpret_cast<const char*>(packet.body), packet.bytes));
            Resolve(server, connection, packet, true);
        }
    }

    uint32 KnownTo(uint32 connection) noexcept {
        uint32 known = 0;
        for (const NetObjectId id : ids) {
            known += Server().RecordState(connection, id) != NetRecordState::None ? 1 : 0;
        }

        return known;
    }

    usize Bytes() noexcept {
        return Server().Memory().connectionBytes;
    }

    ServerSide server;
    Array<RootRef<ReplicatedWriter>> roots;
    Array<NetObjectId> ids;
};

// 할당을 하나씩 실패시킨다. 자리를 잡지 못한 연결 하나만 표시되고 아무것도 보내지 않으며, 나머지가
// 보내는 byte는 실패가 없던 때와 같다. 뺀 뒤에는 같은 번호로 다시 접속할 수 있다.
TEST(NetSparseRecords_OnlyTheConnectionWithoutMemoryFails) {
    ReplicationTypes types;
    uint64 expected[Clients] = {};
    uint32 failures = 0;
    for (uint64 attempt = 0;; ++attempt) {
        NFailAllocator failing(types.allocator);
        ScopedNetAllocatorOverride memory(failing);
        Crowd crowd(types, NetObjectFilter::OwnerOnly);
        uint32 connections[Clients] = {};
        for (uint32& connection : connections) {
            connection = crowd.Connect();
            CHECK(crowd.KnownTo(connection) == 0);
        }

        if (attempt != 0) {
            failing.FailOnAttempt(attempt);
        }

        crowd.SetFilter(NetObjectFilter::Always);
        const bool wasReached = attempt != 0 && failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (attempt != 0 && !wasReached) {
            break; // 실패시킬 할당이 더 없다
        }

        uint64 digests[Clients] = {};
        for (uint32 pass = 0; pass < 3; ++pass) {
            crowd.server.Pass();
            for (uint32 at = 0; at < Clients; ++at) {
                crowd.Send(connections[at], digests[at]);
            }
        }

        uint32 failed = 0;
        for (uint32 at = 0; at < Clients; ++at) {
            const uint32 connection = connections[at];
            if (attempt == 0) {
                expected[at] = digests[at];
                CHECK((digests[at] != 0 && crowd.KnownTo(connection) == Count));
            }

            if (!crowd.Server().HasFailed(connection)) {
                CHECK(digests[at] == expected[at]);
                continue;
            }

            ++failed;
            CHECK((digests[at] == 0 && !crowd.Server().IsTableFull(connection)));
            CHECK(crowd.KnownTo(connection) < Count);
            // 곧 끝날 연결의 어긋남은 잘못이 아니다.
            CHECK(crowd.Server().MatchesScope(connection, crowd.ids[Count - 1]));
            crowd.Server().RemoveConnection(connection);
            CHECK(!crowd.Server().HasFailed(connection));
            CHECK(crowd.Connect() == connection);
            crowd.server.Pass();
            crowd.Send(connection, digests[at]);
            CHECK((crowd.KnownTo(connection) == Count && digests[at] != 0));
        }

        CHECK(failed == (attempt != 0 ? 1U : 0U));
        failures += failed;
    }

    CHECK(failures >= Clients);
}

// 접속하다 자리를 잡지 못하면 그 연결은 없던 것이 된다. 객체를 안다는 기록도 남지 않는다.
TEST(NetSparseRecords_FailedConnectsLeaveNothing) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride memory(failing);
    Crowd crowd(types, NetObjectFilter::Always);
    const uint32 first = crowd.Connect();
    crowd.server.Pass();
    uint64 digest = 0;
    crowd.Send(first, digest);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto added = crowd.Server().AddConnection(0);
        failing.DisableFailure();
        if (added) {
            CHECK((added.Value() == first + 1 && !crowd.Server().HasFailed(added.Value())));
            crowd.Server().RemoveConnection(added.Value());
            break;
        }

        ++failures;
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(!crowd.Server().HasFailed(first + 1));
        CHECK((crowd.KnownTo(first + 1) == 0 && crowd.KnownTo(first) == Count));
    }

    CHECK(failures > 5);
    for (const NetObjectId id : crowd.ids) {
        crowd.Server().Unregister(id);
    }

    crowd.server.Pass();
    crowd.Send(first, digest);
    crowd.server.Pass();
    CHECK(crowd.Server().AwaitingReuse() == 0);
}

// 가질 수 있는 자리를 다 쓴 연결도 메모리가 없는 것과 같이 끝난다. 까닭만 다르다.
TEST(NetSparseRecords_FullTablesEndTheConnection) {
    ReplicationTypes types;
    Crowd crowd(types, NetObjectFilter::OwnerOnly);
    const uint32 connection = crowd.Connect();
    crowd.Server().LimitPages(1);
    CHECK(!crowd.Server().IsTableFull(connection));
    crowd.SetFilter(NetObjectFilter::Always);
    CHECK((crowd.Server().HasFailed(connection) && crowd.Server().IsTableFull(connection)));
    CHECK(crowd.KnownTo(connection) >= 32 * NetRecordPageSlots - 1);
    CHECK(crowd.KnownTo(connection) < Count);
    uint64 digest = 0;
    crowd.server.Pass();
    crowd.Send(connection, digest);
    CHECK((digest == 0 && crowd.Server().ArePagesRight(connection)));
    crowd.Server().RemoveConnection(connection);
    CHECK(!crowd.Server().IsTableFull(connection));
    CHECK(crowd.Server().AddConnection(0).Error() == ErrorCode::CapacityExceeded);
    CHECK(!crowd.Server().HasFailed(connection));
    crowd.Server().LimitPages(10);
    CHECK(crowd.Connect() == connection);
    crowd.server.Pass();
    crowd.Send(connection, digest);
    CHECK((digest != 0 && crowd.KnownTo(connection) == Count));
}

// 객체 수를 따라가는 배열은 모두 한 용량이다. 객체마다 늘리지 않고, 나중에 접속해도 같다.
TEST(NetSparseRecords_TablesShareOneCapacity) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 1'000});
    Array<RootRef<ReplicatedWriter>> roots(types.allocator);
    REQUIRE((server.replication.AddConnection(0) && server.replication.AddConnection(0)));
    usize before = server.replication.Memory().connectionBytes;
    uint32 grown = 0;
    for (uint32 at = 1; at < 1'000; ++at) {
        RootRef<ReplicatedWriter> root = server.Make<ReplicatedWriter>();
        REQUIRE(server.replication.Register(
            {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly}, server.context));
        REQUIRE(roots.TryPushBack(Move(root)));
        const usize now = server.replication.Memory().connectionBytes;
        CHECK(now >= before);
        grown += now != before ? 1 : 0;
        before = now;
    }

    CHECK(grown == 3); // 256, 512, 768, 1,000
    REQUIRE(server.replication.AddConnection(0));
    CHECK(server.replication.Memory().connectionBytes == before / 2 * 3);
}

// 레벨이 한 번에 받는 자리도 같은 용량으로 덮는다.
TEST(NetSparseRecords_LevelsCoverTheirSlots) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 1'000});
    REQUIRE(server.replication.AddConnection(0));
    const usize before = server.replication.Memory().connectionBytes;
    auto level = server.replication.Levels().TryAdd({.key = Guid{1, 2}, .memberCount = 700});
    REQUIRE(level);
    const usize covered = server.replication.Memory().connectionBytes;
    CHECK(covered > before);
    REQUIRE(server.replication.AddConnection(0));
    CHECK(server.replication.Memory().connectionBytes == covered * 2);
    server.Pass();
}

// 자리를 늘리다 어디에서 실패해도 그 등록만 없던 것이 되고, 다음 등록이 남은 것부터 잇는다.
TEST(NetSparseRecords_FailedGrowthIsRetried) {
    ReplicationTypes types;
    uint32 failures = 0;
    bool wasReached = true;
    for (uint64 attempt = 1; wasReached; ++attempt) {
        NFailAllocator failing(types.allocator);
        ScopedNetAllocatorOverride memory(failing);
        ServerSide server(types, {.maxObjects = 1'000});
        const auto first = server.replication.AddConnection(0);
        const auto second = server.replication.AddConnection(0);
        REQUIRE((first && second));
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        Array<NetObjectId> ids(types.allocator);
        const auto add = [&]() noexcept {
            RootRef<ReplicatedWriter> root = server.Make<ReplicatedWriter>();
            auto id = server.replication.Register({.root = root.Handle()}, server.context);
            if (id) {
                CHECK((roots.TryPushBack(Move(root)) && ids.TryPushBack(id.Value())));
            }

            return id.IsOk();
        };
        while (ids.Size() < 255) {
            REQUIRE(add());
        }

        failing.FailOnAttempt(attempt);
        failures += add() ? 0 : 1;
        wasReached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        for (uint32 count = 0; count < 20; ++count) {
            REQUIRE(add());
        }

        server.Pass();
        for (const uint32 connection : {first.Value(), second.Value()}) {
            if (server.replication.HasFailed(connection)) {
                continue; // 늘린 뒤 들이다가 실패했다
            }

            CHECK(server.replication.ArePagesRight(connection));
            for (const NetObjectId id : ids) {
                CHECK(server.replication.RecordState(connection, id) == NetRecordState::Creating);
            }
        }
    }

    CHECK(failures > 25);
}

// 모르게 된 객체의 자리는 돌려준다. 남기게 하면 그대로 갖는다.
TEST(NetSparseRecords_ForgottenObjectsGiveTheirMemoryBack) {
    ReplicationTypes types;
    usize bytes[2] = {};
    for (uint32 keeps = 0; keeps < 2; ++keeps) {
        Crowd crowd(types, NetObjectFilter::OwnerOnly);
        crowd.Server().SetKeepsPages(keeps != 0);
        const uint32 connection = crowd.Connect();
        const usize empty = crowd.Bytes();
        crowd.SetFilter(NetObjectFilter::Always);
        uint64 digest = 0;
        crowd.server.Pass();
        crowd.Send(connection, digest);
        const usize full = crowd.Bytes();
        CHECK(full > empty);
        crowd.SetFilter(NetObjectFilter::OwnerOnly);
        crowd.server.Pass();
        crowd.Send(connection, digest);
        crowd.server.Pass(); // 결말까지 온 것을 놓는 패스다
        CHECK(crowd.KnownTo(connection) == 0);
        bytes[keeps] = full - crowd.Bytes();
        CHECK((keeps != 0) == (crowd.Bytes() == full));
    }

    CHECK((bytes[0] != 0 && bytes[1] == 0));
}

// 연결 하나만 소유하는 객체를, 접속할 때 잡아 두는 것보다 많이 만든다.
struct Belongings {
    explicit Belongings(ServerSide& given) noexcept
        : server(given), roots(NetAllocator()), ids(NetAllocator()) {
        for (uint32 at = 0; at < Count; ++at) {
            RootRef<ReplicatedWriter> root = server.Make<ReplicatedWriter>();
            auto id = server.replication.Register(
                {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly}, server.context);
            REQUIRE(id);
            REQUIRE(ids.TryPushBack(id.Value()));
            REQUIRE(roots.TryPushBack(Move(root)));
        }
    }

    void Give(uint32 connection) noexcept {
        for (const NetObjectId id : ids) {
            CHECK(server.replication.SetOwner(id, connection));
        }
    }

    // 이 연결만 자리를 잡지 못하게 한다.
    void Fail(uint32 connection, NFailAllocator& failing) noexcept {
        failing.FailFromAttempt(1);
        Give(connection);
        failing.DisableFailure();
        CHECK(server.replication.HasFailed(connection));
    }

    uint32 KnownTo(uint32 connection) const noexcept {
        uint32 known = 0;
        for (const NetObjectId id : ids) {
            known += server.replication.RecordState(connection, id) != NetRecordState::None ? 1 : 0;
        }

        return known;
    }

    ServerSide& server;
    Array<RootRef<ReplicatedWriter>> roots;
    Array<NetObjectId> ids;
};

// 자리를 잡지 못한 연결은 뺄 때까지 그대로 둔다. 메모리가 돌아와도 들이거나 내보내지 않고, 필터에
// 묻지 않고, RPC를 쌓거나 보내지 않고, 필수 객체가 막혔다고 알리지 않는다. 다른 연결은 그대로다.
TEST(NetSparseRecords_FailedConnectionsAreLeftAlone) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride memory(failing);
    server_filter::TestFilter filter(server_filter::Rule::Shown);
    server_filter::FilterBed rig(types);
    RpcEventBed& bed = rig.bed;
    const uint32 failed = bed.Connection(0);
    const uint32 whole = bed.Connection(1);
    rig.View(1, 0.0);
    rig.Add("shown", filter);
    rig.Show(filter, 0, 1U << 1);
    rig.Show(filter, 1, 1U << 1);
    const auto told = bed.Add();
    const auto owned = bed.Add({.owner = 0});
    const auto spatial = rig.Spawn(0.0);
    const auto custom = rig.SpawnCustom("shown", 1);
    const auto hidden = rig.SpawnCustom("shown", 2);
    rig.Sync(2);
    for (uint32 at = 0; at < 2; ++at) {
        CHECK((rig.Has(told.id, at) && rig.Has(spatial.id, at) && rig.Has(custom.id, at)));
        CHECK(!rig.Has(hidden.id, at));
    }

    Array<uint8> bytes(types.allocator);
    REQUIRE(bytes.TryResize(1'500));
    bed.Server(told).SendLoad(bytes);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Rpcs().PendingCalls(failed) == 1));

    Belongings belongings(bed.server);
    belongings.Fail(failed, failing);
    CHECK(!rig.Server().HasFailed(whole));
    const uint32 known = belongings.KnownTo(failed);
    CHECK(known < Count);

    // RPC다. 앞의 것은 이미 쌓였지만 보내지 않는다.
    bed.Server(told).SendTell(1);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Rpcs().PendingCalls(whole) == 2));
    CHECK(bed.Rpcs().PendingCalls(failed) == 1);
    bed.Server(owned).SendAnswer(1);
    CHECK(bed.last.drop == NetRpcDrop::NoRecipient);
    TestMessages messages(types.allocator);
    bed.Pass();
    (void)bed.Rpcs().SendMessages(failed, messages);
    CHECK((messages.Count() == 0 && messages.attempts == 0));
    (void)bed.Rpcs().SendMessages(whole, messages);
    CHECK(messages.Count() == 1);
    CHECK(messages.DeliverNext(bed.server, bed.Client(1), whole));

    // 범위다.
    LogCounter logs(types.allocator);
    const NetObjectId watched[] = {hidden.id};
    rig.Server().SetViewTargets(failed, watched);
    rig.Server().SetViewTargets(whole, watched);
    rig.Put(custom.id, 0.0);
    rig.SetData(custom.id, 2);
    CHECK(rig.Interest().SetPlace(spatial.id.Index(), {server_interest::Away, 0.0, 0.0}, false));
    filter.asked = 0;
    rig.Sync(4);
    CHECK(filter.asked == 2 * 4); // 두 객체를 네 패스에 한 연결만 묻는다
    CHECK(logs.warnings == 1);
    CHECK((!rig.Has(spatial.id, 1) && !rig.Has(custom.id, 1)));
    CHECK((rig.Has(spatial.id, 0) && rig.Has(custom.id, 0)));
    belongings.Give(0);
    belongings.Give(failed);
    CHECK(belongings.KnownTo(failed) <= known);
    CHECK(rig.Server().HasFailed(failed));
}

// 레벨의 번호도 알리지 않는다.
TEST(NetSparseRecords_FailedConnectionsHearNoLevels) {
    ReplicationTypes types;
    for (uint32 turn = 0; turn < 2; ++turn) {
        const bool hasFailed = turn != 0;
        NFailAllocator failing(types.allocator);
        ScopedNetAllocatorOverride memory(failing);
        LevelRig rig(types, {.maxObjects = 1'024});
        Belongings belongings(rig.server);
        (void)rig.Open(1);
        (void)rig.Load(1);
        rig.Report();
        while (rig.HearReport()) {
        }

        if (hasFailed) {
            belongings.Fail(rig.connection, failing);
        }

        rig.Speak();
        CHECK((rig.down.Count() == 0) == hasFailed);
    }
}

// 객체가 끝난 흐름은 다음 RPC 패스까지 목록에 남는다. 그 앞에 자리가 놓이고 World가 끝나도 된다.
TEST(NetSparseRecords_RpcsEndAfterTheirRecordsAreReleased) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    bed.Pass(); // 만들기를 아직 싣지 않았다
    bed.Server(object).SendTell(1);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Rpcs().PendingCalls(bed.Connection()) == 1));
    CHECK(bed.server.replication.SetFilter(object.id, NetObjectFilter::OwnerOnly, false));
    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
    bed.server.Pass();
    CHECK(bed.server.replication.ArePagesRight(bed.Connection()));
    bed.Rpcs().End();
    CHECK(bed.IsBalanced());
}

// 레벨의 번호를 알리는 메시지는 구성원의 자리를 모두 잡은 뒤에 보낸다. 잡지 못하면 아무것도
// 약속하지 않고 다음 패스에 다시 한다. 연결은 끝나지 않는다.
struct FullLevelRig {
    explicit FullLevelRig(ReplicationTypes& types) noexcept
        : rig(types, {.maxObjects = 1'024}), roots(types.allocator) {
        Fill();
    }

    // 다음 객체가 새 묶음을 써야 할 때까지 채운다.
    void Fill() noexcept {
        constexpr uint32 ChunkSlots = 32 * NetRecordPageSlots;
        for (uint32 next = 0; next % ChunkSlots != ChunkSlots - 1;) {
            RootRef<ReplicatedWriter> root = rig.server.Make<ReplicatedWriter>();
            auto id = rig.server.replication.Register({.root = root.Handle()}, rig.server.context);
            REQUIRE(id);
            next = id.Value().Index();
            REQUIRE(roots.TryPushBack(Move(root)));
            REQUIRE(rig.plain.TryPushBack(id.Value()));
        }

        rig.Exchange();
        CHECK(rig.HasConverged());
    }

    // 다음 객체가 자기 page의 마지막 칸을 쓰게 한다. 앞의 칸들은 이 연결이 모르는 객체다.
    void HideNeighbors() noexcept {
        for (uint32 count = 1; count < NetRecordPageSlots; ++count) {
            RootRef<ReplicatedWriter> root = rig.server.Make<ReplicatedWriter>();
            CHECK(rig.server.replication.Register(
                {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly}, rig.server.context));
            REQUIRE(roots.TryPushBack(Move(root)));
        }
    }

    LevelRig rig;
    Array<RootRef<ReplicatedWriter>> roots;
};

// 자리의 한계에 닿은 것이면 다시 해도 같으므로 기다리지 않고 연결을 끝낸다.
TEST(NetSparseRecords_LevelMessagesEndAtTheLimit) {
    ReplicationTypes types;
    FullLevelRig full(types);
    LevelRig& rig = full.rig;
    full.HideNeighbors();
    (void)rig.Open(1);
    (void)rig.Load(1);
    rig.Report();
    while (rig.HearReport()) {
    }

    rig.server.replication.LimitPages(1);
    const NetObjectId id = rig.IdOf(1, 0);
    rig.Speak(true);
    CHECK((rig.server.replication.HasFailed(rig.connection) &&
           rig.server.replication.IsTableFull(rig.connection)));
    CHECK(rig.RecordOf(id) == NetRecordState::None);
}

TEST(NetSparseRecords_LevelMessagesWaitForMemory) {
    ReplicationTypes types;
    uint32 waited[2] = {};
    for (uint32 isLate = 0; isLate < 2; ++isLate) {
        bool wasReached = true;
        for (uint64 attempt = 1; wasReached; ++attempt) {
            NFailAllocator failing(types.allocator);
            ScopedNetAllocatorOverride memory(failing);
            FullLevelRig full(types);
            LevelRig& rig = full.rig;
            if (isLate == 0) {
                // 다음 구성원과 page를 함께 쓰면 그것이 대신 잡아 줘서 실패가 드러나지 않는다.
                full.HideNeighbors();
            }

            ServerLevel& level = rig.Open(1);
            const uint32 serial = rig.Load(1);
            NetObjectId late;
            if (isLate != 0) {
                rig.Exchange();
                CHECK(rig.LinkOf(1) == NetLevelLink::Open);
                full.Fill();
                late = rig.AddLate(level, 100);
                CHECK(!rig.Place(1, serial, 100).IsNull());
            } else {
                rig.Report();
                while (rig.HearReport()) {
                }
            }

            const NetObjectId id = isLate != 0 ? late : rig.IdOf(1, 0);
            CHECK(id.Index() % (32 * NetRecordPageSlots) ==
                  (isLate != 0 ? 0 : NetRecordPageSlots - 1));
            failing.FailOnAttempt(attempt);
            rig.Speak(true);
            wasReached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK(!rig.server.replication.HasFailed(rig.connection));
            waited[isLate] += rig.RecordOf(id) == NetRecordState::None ? 1 : 0;
            rig.Exchange();
            CHECK((rig.LinkOf(1) == NetLevelLink::Open && rig.HasConverged()));
            CHECK(rig.RecordOf(id) == NetRecordState::Present);
        }
    }

    CHECK((waited[0] != 0 && waited[1] != 0));
}

} // namespace net_sparse_records_tests_file
} // namespace rocks::net::test
