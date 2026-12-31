#include "NetReplicationTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>

// 등록을 풀지 않은 채 상태를 잃은 객체와 부분을 정리하는 시험이다(Docs/Design/GameNetworking
// 6.17절): 회수, 첫 패스 전의 파괴 요청, 타입 교체 실패.
namespace rocks::net::test {
namespace net_replication_lost_object_tests_file {

using namespace reflection_fixture;

NetObjectId Register(ServerSide& server, const NetObjectDesc& desc) noexcept {
    auto id = server.replication.Register(desc, server.context);
    CHECK(id);
    return id ? id.Value() : NetObjectId{};
}

uint32 Connect(ServerSide& server) noexcept {
    auto connection = server.replication.AddConnection(0);
    CHECK(connection);
    return connection ? connection.Value() : 0;
}

Span<const NetObjectId> One(const NetObjectId& id) noexcept {
    return Span<const NetObjectId>(&id, 1);
}

// 부분 하나를 잃은 채로 복제를 끝내도 객체는 받는 쪽에 남는다.
TEST(NetReplication_LostPartsDoNotEndTheRest) {
    ReplicationTypes types;
    for (const bool base : {true, false}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = part.Handle()}};
        const NetObjectId id =
            Register(server, {.root = root.Handle(),
                              .subobjects = base ? Span<const NetBasePart>(subobjects)
                                                 : Span<const NetBasePart>()});
        if (!base) {
            REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        }

        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
        REQUIRE((copy != nullptr && client.replication.PartCount(id) == 2));

        // 다음 패스가 정리하기 전이다.
        REQUIRE(server.Get(root).SetGold(5));
        part.Reset();
        REQUIRE(server.registry.Collect(server.access));
        server.replication.StopReplication(id, server.context);
        server.Pass();
        (void)Deliver(server, client, connection);
        (void)Deliver(server, client, connection);
        CHECK((client.host.detached == 1 && client.host.destroyed == 0));
        CHECK((copy->gold == 5 && client.host.subobjectsDestroyed == 1));
        CHECK(server.replication.AwaitingReuse() == 0);
    }
}

TEST(NetReplication_LostRootsAreDestroyedWhenStopped) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    root.Reset();
    REQUIRE(server.registry.Collect(server.access));
    LogCounter logs(types.allocator);
    server.replication.StopReplication(id, server.context);
    CHECK((logs.errors == 1 && !server.replication.IsRegistered(id)));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.host.detached == 0 && client.host.destroyed == 1));
    CHECK(client.replication.ObjectCount() == 0);
}

// 처음 상태를 담기 전에 파괴 요청된 부분은 담을 수 없다. 회수를 기다리며 나머지를 막지 않는다.
TEST(NetReplication_PartsDestroyedBeforeTheFirstPassDoNotBlock) {
    ReplicationTypes types;
    for (const bool base : {true, false}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedModel>();
        auto part = server.Make<ReplicatedWriter>();
        auto next = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = part.Handle()}};
        const NetObjectId id =
            Register(server, {.root = root.Handle(),
                              .subobjects = base ? Span<const NetBasePart>(subobjects)
                                                 : Span<const NetBasePart>()});
        if (!base) {
            server.Pass();
            (void)Deliver(server, client, connection);
            REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        }

        LogCounter logs(types.allocator);
        server.Get(root).health = 7;
        server.Mark(root.Handle(), "health");
        REQUIRE(server.registry.RequestDestroy(server.access, part.Handle()));
        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedModel* copy = client.Get<ReplicatedModel>(id);
        REQUIRE(copy != nullptr);
        CHECK((copy->health == 7 && client.replication.PartCount(id) == (base ? 2u : 1u)));
        CHECK(HasConverged(server, client, connection, One(id)));
        CHECK(server.replication.IsSettled(connection));

        // 게임은 아직 등록을 풀 차례가 아니었다. 잘못으로 알리지 않는다.
        CHECK(logs.errors == 0);
        CHECK(server.replication.RemoveSubobject(part.Handle()).Error() == ErrorCode::NotFound);
        part.Reset();
        REQUIRE(server.registry.Collect(server.access));
        server.Pass();
        CHECK((Deliver(server, client, connection) == 0 && logs.errors == 0));

        // 구성의 변화가 어긋나지 않아 다음 변화도 간다.
        REQUIRE(server.replication.AddSubobject(id, next.Handle(), server.context));
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(HasConverged(server, client, connection, One(id)));
        CHECK(server.replication.IsSettled(connection));
    }
}

// 처음 값을 담지 못한 것과 패스를 연 뒤에 회수된 것은 보낼 수 없으므로 기다리는 것으로 세지 않는다.
TEST(NetReplication_QueuesDoNotCountWhatCannotBeSent) {
    constexpr uint32 Count = 3;
    bool wasPartial = false;
    bool isDone = false;
    for (uint64 attempt = 1; !isDone; ++attempt) {
        REQUIRE(attempt < 200);
        rocks::test::NFailAllocator failing(NetAllocator());
        ScopedNetAllocatorOverride scope(failing);
        ReplicationTypes types;
        LogCounter logs(types.allocator);
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        RootRef<ReplicatedWriter> roots[Count];
        for (RootRef<ReplicatedWriter>& root : roots) {
            root = server.Make<ReplicatedWriter>();
            REQUIRE(server.Get(root).title.TryAssign("Ann"));
            (void)Register(server, {.root = root.Handle()});
        }

        failing.FailOnAttempt(attempt);
        server.Pass(true);
        isDone = failing.Attempts() < attempt;
        failing.DisableFailure();
        (void)Deliver(server, client, connection);
        const uint32 sent = client.replication.ObjectCount();
        CHECK(server.replication.LinkCounts(connection).pending == sent);
        wasPartial = wasPartial || (sent != 0 && sent != Count);
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(client.replication.ObjectCount() == Count);

        for (const RootRef<ReplicatedWriter>& root : roots) {
            REQUIRE(server.Get(root).SetGold(5));
        }

        server.Pass();
        roots[1].Reset();
        REQUIRE(server.registry.Collect(server.access));
        (void)Deliver(server, client, connection);
        CHECK(server.replication.LinkCounts(connection).pending == Count - 1);
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((client.replication.ObjectCount() == Count - 1 && logs.errors == 1));
    }

    CHECK(wasPartial);
}

TEST(NetReplication_ObjectsDestroyedBeforeTheFirstPassAreNotSent) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedWriter>();
    LogCounter logs(types.allocator);
    const NetObjectId id = Register(server, {.root = root.Handle()});
    const NetObjectId otherId = Register(server, {.root = other.Handle()});
    REQUIRE(server.registry.RequestDestroy(server.access, root.Handle()));
    server.Pass();
    CHECK((!server.replication.IsRegistered(id) && logs.errors == 0));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.host.spawned == 1 && server.replication.AwaitingReuse() == 0));
    CHECK(HasConverged(server, client, connection, One(otherId)));
    server.replication.Unregister(id); // 게임이 뒤늦게 풀어도 된다
    CHECK(server.replication.IsRegistered(otherId));
}

// 처음 상태를 담지 못한 부분은 끝낼 때에도 보내지 않는다. 보내면 받는 쪽에 객체에 없던 값이 남는다.
TEST(NetReplication_PartsNeverReadAreLeftOutWhenStopped) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto part = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);

    LogCounter logs(types.allocator);
    REQUIRE(server.Get(part).SetSpeed(8));
    REQUIRE(server.Get(other).SetSpeed(9));
    REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
    REQUIRE(server.replication.AddSubobject(id, other.Handle(), server.context));
    REQUIRE(server.registry.RequestDestroy(server.access, part.Handle()));
    REQUIRE(server.Get(root).SetSpeed(5));
    server.replication.StopReplication(id, server.context);
    server.Pass();
    (void)Deliver(server, client, connection);
    (void)Deliver(server, client, connection);
    CHECK((client.host.detached == 1 && client.host.destroyed == 0 && copy->speed == 5));
    CHECK((client.host.subobjectsMade == 1 && client.host.subobjectsDestroyed == 0));
    CHECK((server.replication.AwaitingReuse() == 0 && logs.errors == 0));
}

// 루트를 담지 못했으면 남길 것이 없다.
TEST(NetReplication_ObjectsNeverReadAreNotSentWhenStopped) {
    ReplicationTypes types;
    for (const bool wholeObject : {true, false}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = part.Handle()}};
        const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
        LogCounter logs(types.allocator);
        REQUIRE(server.registry.RequestDestroy(server.access,
                                               wholeObject ? root.Handle() : part.Handle()));
        server.replication.StopReplication(id, server.context);
        CHECK(!server.replication.IsRegistered(id));
        server.Pass();
        CHECK(Deliver(server, client, connection) == 0);
        CHECK((client.host.spawned == 0 && server.replication.AwaitingReuse() == 0));
        CHECK((server.replication.IsSettled(connection) && logs.errors == 0));
    }
}

// 끝낼 때 처음 읽는 부분도 메모리가 없으면 뺀다. 읽다 만 부분을 보내면 틀린 값으로 남는다.
TEST(NetReplication_PartsHalfReadAreLeftOutWhenStopped) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 left = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        REQUIRE((server.Get(part).SetSpeed(8) && server.Get(part).AddMark(5)));
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        (void)Deliver(server, client, connection);
        REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        REQUIRE(server.Get(root).SetSpeed(5));

        struct Seen {
            ClientSide& client;
            usize parts = 0;
            bool right = false;
        } seen{client};
        client.host.onCallUser = &seen;
        client.host.onCall = [](void* user, HostCall call, NetObjectId object) noexcept {
            auto& seen = *static_cast<Seen*>(user);
            if (call != HostCall::Detach) {
                return;
            }

            seen.parts = seen.client.replication.PartCount(object);
            const ReplicatedWriter* copy = seen.client.Get<ReplicatedWriter>(object, 1);
            seen.right =
                seen.parts == 1 || (copy != nullptr && copy->speed == 8 && copy->marks.Size() == 1);
        };
        failing.FailOnAttempt(attempt);
        server.replication.StopReplication(id, server.context);
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        server.Pass();
        for (uint32 round = 0; round < 3; ++round) {
            (void)Deliver(server, client, connection);
        }

        CHECK((client.host.detached == 1 && client.host.destroyed == 0 && seen.right));
        CHECK(server.replication.AwaitingReuse() == 0);
        left += seen.parts == 1 ? 1 : 0;
    }

    CHECK(left > 0);
}

// 담은 뒤에 파괴 요청한 객체는 담은 값으로 남는다.
TEST(NetReplication_ObjectsDestroyedBeforeStoppingKeepTheLastRead) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    REQUIRE(server.Get(root).SetSpeed(4));
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    LogCounter logs(types.allocator);
    REQUIRE(server.Get(root).SetSpeed(9));
    REQUIRE(server.registry.RequestDestroy(server.access, root.Handle()));
    server.replication.StopReplication(id, server.context);
    server.Pass();
    (void)Deliver(server, client, connection);
    (void)Deliver(server, client, connection);
    CHECK((client.host.detached == 1 && client.host.destroyed == 0 && copy->speed == 4));
    CHECK((server.replication.AwaitingReuse() == 0 && logs.errors == 0));
}

// 등록을 잊은 객체는 GC가 버리기로 하고 아직 회수하지 않았을 때 정리해도 알린다. 파괴를 요청했어도
// 회수되기 전에 등록을 풀지 않은 것은 잘못이다.
TEST(NetReplication_ForgottenObjectsAreReportedDuringCollection) {
    ReplicationTypes types;
    for (const bool requested : {false, true}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        const ObjectHandle object = root.Handle();
        const NetObjectId id = Register(server, {.root = object});
        LogCounter logs(types.allocator);
        if (requested) {
            REQUIRE(server.registry.RequestDestroy(server.access, object));
        }

        root.Reset();
        REQUIRE(server.registry.BeginCollection(server.access));
        for (uint32 step = 0; server.registry.CollectionPhase() == GcPhase::Marking; ++step) {
            REQUIRE((step < 100'000 && server.registry.StepCollection(server.access, {1, 0})));
        }

        const auto life = server.registry.InspectLifecycle(server.access, object);
        REQUIRE((life && life.Value() == ObjectLifecycle::Unreachable));
        server.Pass();
        CHECK((!server.replication.IsRegistered(id) && logs.errors == 1));
        CHECK((Deliver(server, client, connection) == 0 && client.host.spawned == 0));
        REQUIRE(server.registry.FinishCollectionDeferringReclaim(server.access));
    }
}

// 담은 뒤에 파괴 요청된 부분은 게임이 뺄 때까지 마지막 값으로 남는다.
TEST(NetReplication_PartsDestroyedLaterKeepTheirState) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto part = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = part.Handle()}};
    const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(server.registry.RequestDestroy(server.access, part.Handle()));
    REQUIRE(server.Get(root).SetSpeed(4));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.Get<ReplicatedWriter>(id)->speed == 4 && client.replication.PartCount(id) == 2));
    CHECK(client.Get<ReplicatedWriter>(id, 1) != nullptr);
    CHECK(server.replication.RemoveSubobject(part.Handle()));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.host.subobjectsDestroyed == 1 && server.replication.IsSettled(connection)));
}

// 패스를 연 뒤에 회수된 객체는 이번에 싣지 않고 다음 패스가 정리한다.
TEST(NetReplication_ObjectsReclaimedAfterThePassWaitForTheNext) {
    ReplicationTypes types;
    for (const bool whole : {true, false}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        auto other = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        const NetObjectId otherId = Register(server, {.root = other.Handle()});
        REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        server.Pass();
        (void)Deliver(server, client, connection);
        REQUIRE(server.Get(root).SetSpeed(1));
        REQUIRE(server.Get(other).SetSpeed(2));
        server.Pass();
        (whole ? root : part).Reset();
        REQUIRE(server.registry.Collect(server.access));
        TestPacket packet;
        WritePacket(server, connection, packet);
        CHECK((packet.itemCount == 1 && !packet.more));
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection, packet, true);
        CHECK(client.Get<ReplicatedWriter>(otherId)->speed == 2);
        CHECK(server.replication.IsRegistered(id));

        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(server.replication.IsRegistered(id) == !whole);
        CHECK(server.replication.IsSettled(connection));
        if (whole) {
            CHECK((client.host.destroyed == 1 && client.replication.Find(id).IsNull()));
            CHECK(HasConverged(server, client, connection, One(otherId)));
        } else {
            const NetObjectId ids[] = {id, otherId};
            CHECK(HasConverged(server, client, connection, ids));
            CHECK(client.Get<ReplicatedWriter>(id)->speed == 1);
        }
    }
}

// 보낼 순서를 정하는 동안 게임 코드가 객체를 회수시킨다. 앞에서 모두 쓸 수 있다고 본 뒤여도 그
// 객체는 싣지 않는다.
TEST(NetReplication_ObjectsReclaimedWhileOrderingWaitForTheNext) {
    class Reclaiming final : public NetPrioritizer {
    public:
        Reclaiming(ServerSide& server, RootRef<ReplicatedWriter>& doomed) noexcept
            : server_(server), doomed_(doomed) {
        }

        double Weigh(const NetFilterConnection&,
                     const NetPriorityObject& object) const noexcept override {
            ++asked;
            if (asked == 1) {
                doomed_.Reset();
                CHECK(server_.registry.Collect(server_.access));
            }

            return object.engineWeight;
        }

        mutable uint32 asked = 0;

    private:
        ServerSide& server_;
        RootRef<ReplicatedWriter>& doomed_;
    };

    ReplicationTypes types;
    // 먼저 묻는 것과 나중에 묻는 것을 저마다 잃는다.
    for (const usize lost : {usize{0}, usize{2}}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        RootRef<ReplicatedWriter> roots[3];
        NetObjectId ids[3];
        for (usize at = 0; at < 3; ++at) {
            roots[at] = server.Make<ReplicatedWriter>();
            ids[at] = Register(server, {.root = roots[at].Handle()});
        }

        server.Pass();
        (void)Deliver(server, client, connection);
        for (int32 at = 0; at < 3; ++at) {
            REQUIRE(server.Get(roots[at]).SetSpeed(at + 1));
        }

        server.Pass();
        const Reclaiming reclaiming(server, roots[lost]);
        server.replication.SetPrioritizer(&reclaiming);
        TestPacket packet;
        WritePacket(server, connection, packet);
        server.replication.SetPrioritizer(nullptr);
        CHECK((reclaiming.asked == 3 && packet.itemCount == 2));
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection, packet, true);
        for (usize at = 0; at < 3; ++at) {
            CHECK(client.Get<ReplicatedWriter>(ids[at])->speed ==
                  (at == lost ? 0 : static_cast<int32>(at) + 1));
        }

        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((!server.replication.IsRegistered(ids[lost]) &&
               client.replication.Find(ids[lost]).IsNull()));
        CHECK(server.replication.IsSettled(connection));
    }
}

// 타입을 다시 읽다가 멈춘 객체를 다음 패스 전에 다시 등록해도 둘이 되지 않는다.
TEST(NetReplication_StoppedByReloadsMayBeRegisteredAgain) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    for (const bool part : {false, true}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto child = server.Make<ReplicatedWriterChild>();
        const NetObjectId id = Register(server, {.root = part ? root.Handle() : child.Handle()});
        if (part) {
            REQUIRE(server.replication.AddSubobject(id, child.Handle(), server.context));
        }

        server.Pass();
        (void)Deliver(server, client, connection);
        auto revision = types.types.RegisterRevision(types.childToken,
                                                     GeneratedType<ReplicatedWriterChild>::Schema(),
                                                     GeneratedType<ReplicatedWriterChild>::Ops());
        REQUIRE(revision);
        types.childToken = revision.Value();
        auto next = types.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
        REQUIRE(next);
        failing.FailFromAttempt(1);
        REQUIRE(server.registry.ReplaceRevision(server.access, child.Handle(), next.Value()));
        failing.DisableFailure();
        REQUIRE(!server.replication.Capture().Find(child.Handle()).IsValid());
        REQUIRE(server.Get(child).SetSpeed(9));
        const uint64 marks = server.replication.AudienceMarks();
        const uint32 lost = server.replication.LostRegistrations();

        NetObjectId now = id;
        if (part) {
            REQUIRE(server.replication.AddSubobject(id, child.Handle(), server.context));
            CHECK(server.replication.Parts(id).Size() == 2);
        } else {
            now = Register(server, {.root = child.Handle()});
            CHECK((!(now == id) && !server.replication.IsRegistered(id)));
        }

        CHECK(server.replication.Find(child.Handle()) == now);
        CHECK((server.replication.LostRegistrations() == lost + 1 &&
               server.replication.AudienceMarks() != marks));
        server.Pass();
        (void)Deliver(server, client, connection);
        (void)Deliver(server, client, connection);
        CHECK(HasConverged(server, client, connection, One(now)));
        CHECK(server.replication.IsSettled(connection));
        CHECK(client.Get<ReplicatedWriterChild>(now, part ? 1 : 0)->speed == 9);
        CHECK((client.host.destroyed == (part ? 0u : 1u) &&
               client.host.subobjectsDestroyed == (part ? 1u : 0u)));
    }
}

} // namespace net_replication_lost_object_tests_file
} // namespace rocks::net::test
