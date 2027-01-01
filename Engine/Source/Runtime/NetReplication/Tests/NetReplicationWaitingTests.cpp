#include "NetReplicationTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>

// 복제를 끝내는 객체와, 받는 쪽이 만들거나 쓰지 못해 미루는 동안에 오는 것의
// 시험이다(Docs/Design/GameNetworking 6.17절).
namespace rocks::net::test {
namespace net_replication_waiting_tests_file {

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

// 끝내는 레코드가 남지 않을 때까지 주고받는다.
void Finish(ServerSide& server, ClientSide& client, uint32 connection) noexcept {
    for (uint32 round = 0; round < 4; ++round) {
        (void)Deliver(server, client, connection, NetMaxBodyBytes);
    }

    CHECK(server.replication.AwaitingReuse() == 0);
}

// 생성이 날아가는 중이거나 큰 레코드가 처리되기 전에 끝내도, 바뀐 필드 그룹의 값까지 간다.
TEST(NetReplication_StoppedObjectsFollowTheGroupsWhileSending) {
    ReplicationTypes types;
    for (const bool large : {false, true}) {
        for (const bool delivered : {false, true}) {
            ServerSide server(types);
            ClientSide client(types);
            const uint32 connection = Connect(server);
            auto group = server.replication.AddGroup("Red");
            REQUIRE(group);
            auto root = server.Make<ReplicatedModel>();
            server.Get(root).alertness = 0.5f;
            RootRef<ReplicatedWriter> parts[8];
            NetBasePart subobjects[8];
            for (usize index = 0; index < 8; ++index) {
                parts[index] = server.Make<ReplicatedWriter>();
                subobjects[index].object = parts[index].Handle();
                for (int32 mark = 0; large && mark < 64; ++mark) {
                    REQUIRE(server.Get(parts[index]).AddMark(mark * 30'000'000));
                }
            }

            const NetObjectId id =
                Register(server, {.root = root.Handle(), .subobjects = subobjects});
            REQUIRE(server.replication.SetFieldGroup(id, "Allies", group.Value()));
            server.Pass();
            TestMessages messages(types.allocator);
            TestPacket create;
            WritePacket(server, connection, create, NetMaxBodyBytes);
            CHECK(create.itemCount == (large ? 0u : 1u));
            CHECK(server.replication.SendLargeRecords(connection, messages, server.context) ==
                  (large ? 1u : 0u));

            server.Get(root).health = 9;
            server.Mark(root.Handle(), "health");
            server.replication.StopReplication(id, server.context);
            server.Pass();
            REQUIRE(server.replication.SetGroupMember(group.Value(), connection, true));
            if (large) {
                CHECK(messages.DeliverNext(server, client, connection));
            } else {
                if (delivered) {
                    CHECK(ReadPacket(client, create.Body()) == ErrorCode::None);
                }

                Resolve(server, connection, create, delivered);
            }

            (void)Deliver(server, client, connection, NetMaxBodyBytes);
            Finish(server, client, connection);
            CHECK((client.host.spawned == 1 && client.host.detached == 1));
            CHECK(client.host.destroyed == 0);
            auto kept = client.registry.Resolve<ReplicatedModel>(client.host.access,
                                                                 client.host.lastDetached);
            REQUIRE(kept);
            const ReplicatedModel& model = *kept.Value().Get().Value();
            CHECK((model.health == 9 && model.alertness == 0.5f));
        }
    }
}

// 끝내는 중인 객체는 객체 그룹을 더 따르지 않는다. 아는 연결이 마지막 값을 받는다.
TEST(NetReplication_StoppedObjectsIgnoreTheirObjectGroup) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto group = server.replication.AddGroup("Red");
    REQUIRE(group);
    REQUIRE(server.replication.SetGroupMember(group.Value(), connections[0], true));
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .group = group.Value()});
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        (void)Deliver(server, clients[index], connections[index]);
    }

    const ReplicatedWriter* copy = clients[0].Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    REQUIRE(server.Get(root).SetSpeed(8));
    server.replication.StopReplication(id, server.context);
    REQUIRE(server.replication.SetGroupMember(group.Value(), connections[0], false));
    REQUIRE(server.replication.SetGroupMember(group.Value(), connections[1], true));
    server.Pass();
    for (uint32 round = 0; round < 2; ++round) {
        for (usize index = 0; index < 2; ++index) {
            (void)Deliver(server, clients[index], connections[index]);
        }
    }

    CHECK((clients[0].host.detached == 1 && clients[0].host.destroyed == 0 && copy->speed == 8));
    CHECK((clients[1].host.spawned == 0 && server.replication.AwaitingReuse() == 0));
}

// 자리를 기다리는 동안 작아진 레코드도 처음 크기의 자리가 나면 간다.
TEST(NetReplication_WaitingLargeRecordsMayShrink) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    messages.room = {.now = 600, .largest = NetMaxReliableMessageBytes};
    const auto send = [&]() noexcept {
        return server.replication.SendLargeRecords(connection, messages, server.context);
    };
    CHECK((send() == 0 && server.stats.Total(StatReplLargeWaiting) == 1));
    server.Get(root).order.Clear();
    server.Pass();
    CHECK((send() == 0 && !server.replication.IsSettled(connection)));
    messages.room.now = NetMaxReliableMessageBytes;
    REQUIRE((send() == 1 && messages.Front().Size() < 600));
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(HasConverged(server, client, connection, One(id)));
    CHECK(server.replication.IsSettled(connection));
}

// 만들지 못한 채 떼어 내기를 받은 객체는 만들어진 뒤에 떼어 낸다. 기다릴 수 없게 되면 한 번 더 해
// 보고, 그래도 안 되면 알린다.
TEST(NetReplication_ObjectsNotYetMadeAreDetachedLater) {
    ReplicationTypes types;
    enum class End {
        Applied,
        Cleared,
        Reused
    };
    for (const End end : {End::Applied, End::Cleared, End::Reused}) {
        for (const ErrorCode later : {ErrorCode::None, ErrorCode::Busy, ErrorCode::NotFound}) {
            if (end == End::Applied && later == ErrorCode::Busy) {
                continue; // 아래의 첫 ApplyPending이다
            }

            ServerSide server(types, {.maxObjects = 2});
            ClientSide client(types, {.maxObjects = 2});
            const uint32 connection = Connect(server);
            auto root = server.Make<ReplicatedWriter>();
            REQUIRE(server.Get(root).SetSpeed(6));
            const NetObjectId id = Register(server, {.root = root.Handle()});
            client.host.spawnError = ErrorCode::Busy;
            server.Pass();
            (void)Deliver(server, client, connection);
            server.replication.StopReplication(id, server.context);
            server.Pass();
            Finish(server, client, connection);
            CHECK((client.replication.ObjectCount() == 1 && client.host.detached == 0));
            CHECK(client.replication.ApplyPending(client.context, 0) == 1);

            LogCounter logs(types.allocator);
            auto next = server.Make<ReplicatedWriter>();
            NetObjectId nextId;
            client.host.spawnError = later;
            if (end == End::Applied) {
                CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            } else if (end == End::Cleared) {
                client.replication.Clear(client.context);
            } else {
                nextId = Register(server, {.root = next.Handle()});
                REQUIRE(nextId.Index() == id.Index());
                server.Pass();
                (void)Deliver(server, client, connection);
            }

            const bool made = later == ErrorCode::None;
            const bool blocked = later == ErrorCode::Busy;
            CHECK(client.host.detached == (made ? 1u : 0u));
            CHECK(client.stats.Total(StatReplDetachedUnfinished) == (blocked ? 1.0 : 0.0));
            CHECK(client.host.destroyed == 0);
            if (made) {
                auto kept = client.registry.Resolve<ReplicatedWriter>(client.host.access,
                                                                      client.host.lastDetached);
                REQUIRE(kept);
                CHECK(kept.Value().Get().Value()->speed == 6);
            }

            if (end != End::Reused) {
                CHECK(logs.errors == (made ? 0u : 1u));
                CHECK(client.host.finished == (made ? 1u : 0u));
                CHECK(client.replication.ObjectCount() == 0);
                CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            } else if (later != ErrorCode::NotFound) {
                CHECK(logs.errors == (made ? 0u : 1u));
                client.host.spawnError = ErrorCode::None;
                CHECK(client.replication.ApplyPending(client.context, 0) == 0);
                CHECK(HasConverged(server, client, connection, One(nextId)));
            }
        }
    }
}

// 마지막 값을 쓰지 못한 채 기다리던 객체도 같다. 막던 것이 풀렸으면 값을 다 쓴 뒤에 놓는다.
TEST(NetReplication_PinnedObjectsAreWrittenOnceMoreBeforeTheEnd) {
    ReplicationTypes types;
    for (const bool cleared : {true, false}) {
        for (const bool released : {true, false}) {
            ServerSide server(types, {.maxObjects = 2});
            ClientSide client(types, {.maxObjects = 2});
            const uint32 connection = Connect(server);
            auto root = server.Make<ReplicatedWriter>();
            auto next = server.Make<ReplicatedWriter>();
            const NetObjectId id = Register(server, {.root = root.Handle()});
            server.Pass();
            (void)Deliver(server, client, connection);
            const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
            REQUIRE(copy != nullptr);
            auto pin =
                client.registry.PinForEncode(client.host.access, client.replication.Find(id));
            REQUIRE(pin);
            REQUIRE(server.Get(root).SetSpeed(3));
            server.replication.StopReplication(id, server.context);
            server.Pass();
            Finish(server, client, connection);
            CHECK((client.host.detached == 0 && copy->speed == 0));

            if (released) {
                pin.Value().Reset();
            }

            LogCounter logs(types.allocator);
            if (cleared) {
                client.replication.Clear(client.context);
            } else {
                const NetObjectId nextId = Register(server, {.root = next.Handle()});
                server.Pass();
                (void)Deliver(server, client, connection);
                CHECK(HasConverged(server, client, connection, One(nextId)));
            }

            CHECK((client.host.detached == 1 && client.host.destroyed == 0));
            CHECK((copy->speed == (released ? 3 : 0) && logs.errors == (released ? 0u : 1u)));
            CHECK(client.stats.Total(StatReplDetachedUnfinished) == (released ? 0.0 : 1.0));
            pin.Value().Reset();
        }
    }
}

// 확인이 늦어 떼어 내기가 또 와도 기다리던 것은 그대로 기다린다.
TEST(NetReplication_RepeatedDetachesKeepWaiting) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    auto pin = client.registry.PinForEncode(client.host.access, client.replication.Find(id));
    REQUIRE(pin);
    REQUIRE(server.Get(root).SetSpeed(3));
    server.replication.StopReplication(id, server.context);
    server.Pass();
    TestPacket values;
    WritePacket(server, connection, values);
    CHECK(ReadPacket(client, values.Body()) == ErrorCode::None);
    Resolve(server, connection, values, true);
    server.Pass();
    TestPacket detach;
    WritePacket(server, connection, detach);
    REQUIRE(detach.itemCount == 1);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(ReadPacket(client, detach.Body()) == ErrorCode::None);
        CHECK(client.stats.Total(StatReplDestroyIgnored) == static_cast<double>(round));
    }

    CHECK((client.host.detached == 0 && client.host.destroyed == 0));
    pin.Value().Reset();
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    CHECK((client.host.detached == 1 && copy->speed == 3));
}

// 놓는 순간의 부분을 적는다.
struct KeptObjects {
    explicit KeptObjects(ClientSide& side) noexcept : client(side) {
        client.host.onCallUser = this;
        client.host.onCall = [](void* user, HostCall call, NetObjectId id) noexcept {
            auto& kept = *static_cast<KeptObjects*>(user);
            if (call == HostCall::Detach && kept.count < 2) {
                kept.ids[kept.count] = id;
                kept.partCounts[kept.count] = kept.client.replication.PartCount(id);
                kept.roots[kept.count++] = kept.client.replication.Find(id);
            }
        };
    }

    ObjectHandle Root(NetObjectId id) const noexcept {
        return ids[0] == id ? roots[0] : ids[1] == id ? roots[1] : ObjectHandle{};
    }

    ClientSide& client;
    NetObjectId ids[2];
    ObjectHandle roots[2];
    usize partCounts[2]{};
    usize count = 0;
};

// 먼저 끝낸 객체가 나중에 끝낸 것을 가리키면, 받는 쪽이 어느 것을 먼저 다루든 놓은 뒤에도 가리킨다.
// 나중에 끝낸 것이 먼저 끝낸 것을 가리키던 참조는 권한 쪽이 이미 null로 보냈다.
TEST(NetReplication_ObjectsDetachedTogetherKeepTheirReferences) {
    ReplicationTypes types;
    enum class End {
        Applied,
        Cleared,
        FirstReused,
        SecondReused
    };
    for (const End end : {End::Applied, End::Cleared, End::FirstReused, End::SecondReused}) {
        for (const uint32 variant : {0u, 1u, 2u, 3u}) {
            const bool pinned = variant >= 2;
            const usize early = variant % 2; // 먼저 끝낼 것
            ServerSide server(types, {.maxObjects = 3});
            ClientSide client(types);
            KeptObjects kept(client);
            const uint32 connection = Connect(server);
            RootRef<ReplicatedReferences> roots[2];
            NetObjectId ids[2];
            for (usize index = 0; index < 2; ++index) {
                roots[index] = server.Make<ReplicatedReferences>();
                ids[index] = Register(server, {.root = roots[index].Handle()});
            }

            const auto link = [&]() noexcept {
                for (usize index = 0; index < 2; ++index) {
                    server.Get(roots[index]).target =
                        WeakObjectRef<Object>(roots[1 - index].Handle());
                    server.Mark(roots[index].Handle(), "target");
                }
            };
            EncodePin pins[2];
            if (pinned) {
                server.Pass();
                (void)Deliver(server, client, connection);
                for (usize index = 0; index < 2; ++index) {
                    auto pin = client.registry.PinForEncode(client.host.access,
                                                            client.replication.Find(ids[index]));
                    REQUIRE(pin);
                    pins[index] = Move(pin.Value());
                }
            } else {
                client.host.spawnError = ErrorCode::Busy;
            }

            link();
            server.Pass();
            (void)Deliver(server, client, connection);
            server.replication.StopReplication(ids[early], server.context);
            server.replication.StopReplication(ids[1 - early], server.context);

            server.Pass();
            Finish(server, client, connection);
            CHECK((client.replication.ObjectCount() == 2 && kept.count == 0));

            client.host.spawnError = ErrorCode::None;
            for (EncodePin& pin : pins) {
                pin.Reset();
            }

            auto next = server.Make<ReplicatedWriter>();
            if (end == End::Applied) {
                CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            } else if (end == End::Cleared) {
                client.replication.Clear(client.context);
            } else {
                const NetObjectId wanted = ids[end == End::FirstReused ? 0 : 1];
                NetObjectId nextId = Register(server, {.root = next.Handle()});
                RootRef<ReplicatedWriter> other;
                if (nextId.Index() != wanted.Index()) {
                    other = server.Make<ReplicatedWriter>();
                    const NetObjectId free = nextId;
                    nextId = Register(server, {.root = other.Handle()});
                    server.replication.Unregister(free);
                }

                REQUIRE(nextId.Index() == wanted.Index());
                server.Pass();
                (void)Deliver(server, client, connection);
                CHECK(HasConverged(server, client, connection, One(nextId)));
            }

            REQUIRE(kept.count == 2);
            CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
            for (usize index = 0; index < 2; ++index) {
                auto root = client.registry.Resolve<ReplicatedReferences>(client.host.access,
                                                                          kept.Root(ids[index]));
                REQUIRE(root);
                const ReplicatedReferences& copy = *root.Value().Get().Value();
                CHECK(copy.target.Handle() ==
                      (index == early ? kept.Root(ids[1 - index]) : ObjectHandle{}));
            }
        }
    }
}

// 기다릴 것이 없어도 같다. 마지막 값을 보낼 것이 있는 쪽은 떼어 내기가 더 늦게 온다.
TEST(NetReplication_DetachedObjectsKeepTheirReferences) {
    ReplicationTypes types;
    for (const bool written : {false, true}) { // 마지막 값이 떼어 내기와 함께 오는지
        for (const usize early : {usize{0}, usize{1}}) {
            ServerSide server(types);
            ClientSide client(types);
            KeptObjects kept(client);
            const uint32 connection = Connect(server);
            RootRef<ReplicatedReferences> roots[2];
            NetObjectId ids[2];
            for (usize index = 0; index < 2; ++index) {
                roots[index] = server.Make<ReplicatedReferences>();
                ids[index] = Register(server, {.root = roots[index].Handle()});
            }

            // 계속 복제하는 객체가 가리키던 것은 null이 된다.
            auto witness = server.Make<ReplicatedReferences>();
            const NetObjectId witnessId = Register(server, {.root = witness.Handle()});
            const auto link = [&]() noexcept {
                for (usize index = 0; index < 2; ++index) {
                    server.Get(roots[index]).target =
                        WeakObjectRef<Object>(roots[1 - index].Handle());
                    server.Mark(roots[index].Handle(), "target");
                }
            };
            server.Get(witness).target = WeakObjectRef<Object>(roots[0].Handle());
            if (!written) {
                link();
            }

            server.Pass();
            (void)Deliver(server, client, connection);
            if (written) {
                link();
            }

            server.replication.StopReplication(ids[early], server.context);
            server.replication.StopReplication(ids[1 - early], server.context);
            server.Pass();
            Finish(server, client, connection);
            REQUIRE(kept.count == 2);
            CHECK(client.replication.ObjectCount() == 1);
            CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
            for (usize index = 0; index < 2; ++index) {
                auto root = client.registry.Resolve<ReplicatedReferences>(client.host.access,
                                                                          kept.Root(ids[index]));
                REQUIRE(root);
                const ReplicatedReferences& copy = *root.Value().Get().Value();
                CHECK(copy.target.Handle() ==
                      (index == early ? kept.Root(ids[1 - index]) : ObjectHandle{}));
            }

            auto left = client.registry.Resolve<ReplicatedReferences>(
                client.host.access, client.replication.Find(witnessId));
            REQUIRE(left);
            CHECK(left.Value().Get().Value()->target.Handle().IsNull());
        }
    }
}

// 놓은 객체의 번호는 서버가 다시 쓸 때까지 그 객체와 부분을 가리킨다. 값이 그보다 늦게 쓰여도
// 남는다.
TEST(NetReplication_NumbersOfDetachedObjectsStayUntilReused) {
    ReplicationTypes types;
    enum class Then {
        Written,
        Lost,
        Cleared,
        Reused,       // 새 객체가 온 뒤에야 쓸 수 있게 된다
        WrittenAtLast // 새 객체가 올 때에 쓸 수 있다
    };
    for (const Then then :
         {Then::Written, Then::Lost, Then::Cleared, Then::Reused, Then::WrittenAtLast}) {
        ServerSide server(types, {.maxObjects = 3});
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto from = server.Make<ReplicatedReferences>();
        auto root = server.Make<ReplicatedWriter>();
        auto base = server.Make<ReplicatedWriter>();
        auto added = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = base.Handle()}};
        const NetObjectId id = Register(server, {.root = from.Handle()});
        const NetObjectId target =
            Register(server, {.root = root.Handle(), .subobjects = subobjects});
        REQUIRE(server.replication.AddSubobject(target, added.Handle(), server.context));
        server.Pass();
        (void)Deliver(server, client, connection);

        const ObjectHandle targets[] = {root.Handle(), base.Handle(), added.Handle()};
        NetObjectReference numbers[3];
        ObjectHandle copies[3];
        for (usize part = 0; part < 3; ++part) {
            numbers[part] = server.replication.FindReference(targets[part]);
            copies[part] = client.replication.Find(numbers[part]);
            CHECK(!copies[part].IsNull());
            REQUIRE(server.Get(from).members.TryPushBack(WeakObjectRef<Object>(targets[part])));
        }

        const ObjectHandle copy = client.replication.Find(id);
        auto pin = client.registry.PinForEncode(client.host.access, copy);
        REQUIRE(pin);
        server.Mark(from.Handle(), "members");
        server.replication.StopReplication(id, server.context);
        server.replication.StopReplication(target, server.context);
        server.Pass();
        Finish(server, client, connection);

        // 가리키는 쪽만 기다린다. 놓은 쪽은 더 복제하지 않지만 번호로는 찾는다.
        CHECK((client.host.detached == 1 && client.replication.ObjectCount() == 1));
        CHECK((client.replication.Find(target).IsNull() &&
               client.replication.PartCount(target) == 0 &&
               client.replication.RoleOf(target) == NetRole::None &&
               !client.replication.StateOf(target).IsValid()));
        for (usize part = 0; part < 3; ++part) {
            CHECK(client.replication.Find(numbers[part]) == copies[part]);
        }

        LogCounter logs(types.allocator);
        if (then != Then::Reused) {
            pin.Value().Reset();
        }

        if (then == Then::Lost) {
            client.host.Lose(copies[0]);
        }

        if (then == Then::Written || then == Then::Lost) {
            CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        } else if (then == Then::Cleared) {
            client.replication.Clear(client.context);
        } else {
            auto next = server.Make<ReplicatedWriter>();
            auto other = server.Make<ReplicatedWriter>();
            NetObjectId nextId = Register(server, {.root = next.Handle()});
            if (nextId.Index() != target.Index()) {
                const NetObjectId free = nextId;
                nextId = Register(server, {.root = other.Handle()});
                server.replication.Unregister(free);
            }

            REQUIRE(nextId.Index() == target.Index());
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK(!client.replication.Find(nextId).IsNull());
            pin.Value().Reset();
            CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        }

        CHECK((client.host.detached == 2 && client.host.destroyed == 0 && logs.errors == 0));
        for (const NetObjectReference& number : numbers) {
            CHECK(client.replication.Find(number).IsNull() ==
                  (then != Then::Written && then != Then::Lost));
        }

        auto left = client.registry.Resolve<ReplicatedReferences>(client.host.access, copy);
        REQUIRE(left);
        const ReplicatedReferences& kept = *left.Value().Get().Value();
        REQUIRE(kept.members.Size() == 3);
        for (usize part = 0; part < 3; ++part) {
            CHECK(kept.members[part].Handle() ==
                  (then == Then::Lost || then == Then::Reused ? ObjectHandle{} : copies[part]));
        }
    }
}

// generation은 한 바퀴 돌면 같은 수가 된다. 그사이의 객체를 못 본 연결도 새 객체로 다룬다.
TEST(NetReplication_WrappedNumbersReplaceDetachedObjects) {
    ReplicationTypes types;
    for (const bool waiting : {false, true}) { // 떼어 내기를 아직 기다리는지
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        (void)Deliver(server, client, connection);
        const ObjectHandle copy = client.replication.Find(id);
        auto pin = client.registry.PinForEncode(client.host.access, copy);
        REQUIRE(pin);
        REQUIRE(server.Get(root).SetSpeed(4));
        if (!waiting) {
            pin.Value().Reset();
        }

        server.replication.StopReplication(id, server.context);
        server.Pass();
        Finish(server, client, connection);
        REQUIRE((client.host.detached == (waiting ? 0u : 1u) &&
                 server.replication.AwaitingReuse() == 0));

        auto next = server.Make<ReplicatedWriter>();
        NetObjectId nextId = Register(server, {.root = next.Handle()});
        for (uint32 round = 0; round < 512 && !(nextId == id); ++round) {
            server.replication.Unregister(nextId);
            nextId = Register(server, {.root = next.Handle()});
        }

        REQUIRE(nextId == id);
        pin.Value().Reset();
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(HasConverged(server, client, connection, One(nextId)));
        CHECK(!(client.replication.Find(nextId) == copy));
        CHECK((client.host.IsDetached(copy) && client.host.destroyed == 0));
        auto kept = client.registry.Resolve<ReplicatedWriter>(client.host.access, copy);
        REQUIRE(kept);
        CHECK(kept.Value().Get().Value()->speed == 4);
    }
}

// 마지막 값을 잃어 늦게 다시 보내는 동안에는, 그 값이 가리키는 대상의 번호를 다른 객체에 쓰지
// 않는다.
TEST(NetReplication_NumbersWaitForEarlierLastValues) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 3});
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto target = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = from.Handle()});
    const NetObjectId targetId = Register(server, {.root = target.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ObjectHandle copy = client.replication.Find(id);
    const ObjectHandle targetCopy = client.replication.Find(targetId);

    server.Get(from).target = WeakObjectRef<Object>(target.Handle());
    server.Mark(from.Handle(), "target");
    server.replication.StopReplication(id, server.context);
    server.Pass();
    TestPacket lost;
    WritePacket(server, connection, lost);
    REQUIRE(lost.bytes != 0);

    server.replication.StopReplication(targetId, server.context);
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    CHECK((client.host.detached == 1 && client.host.IsDetached(targetCopy)));
    Resolve(server, connection, lost, false);
    Resolve(server, connection, packet, true);

    // 대상은 확인됐지만 먼저 끝낸 것이 남았다.
    CHECK(server.replication.AwaitingReuse() == 2);
    auto next = server.Make<ReplicatedWriter>();
    const auto early = server.replication.Register({.root = next.Handle()}, server.context);
    CHECK((!early && early.Error() == ErrorCode::CapacityExceeded));

    server.Pass();
    Finish(server, client, connection);
    CHECK((client.host.detached == 2 && server.replication.AwaitingReuse() == 0));
    auto kept = client.registry.Resolve<ReplicatedReferences>(client.host.access, copy);
    REQUIRE(kept);
    CHECK(kept.Value().Get().Value()->target.Handle() == targetCopy);

    const NetObjectId nextId = Register(server, {.root = next.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(HasConverged(server, client, connection, One(nextId)));
}

// 계속 복제하는 객체의 참조는 서버가 null을 보낼 때 바뀐다. 보이지 않는 필드는 그대로 가리킨다.
TEST(NetReplication_HiddenReferencesKeepDetachedTargets) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto target = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = from.Handle()});
    const NetObjectId targetId = Register(server, {.root = target.Handle()});
    server.Get(from).target = WeakObjectRef<Object>(target.Handle());
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    const ObjectHandle targetCopy = client.replication.Find(targetId);
    REQUIRE((copy != nullptr && copy->target.Handle() == targetCopy));

    const Guid field = server.FieldId(from.Handle(), "target");
    REQUIRE(server.replication.SetFieldReplicated(from.Handle(), field, false));
    server.replication.StopReplication(targetId, server.context);
    server.Pass();
    Finish(server, client, connection);
    CHECK((client.host.detached == 1 && copy->target.Handle() == targetCopy));

    REQUIRE(server.replication.SetFieldReplicated(from.Handle(), field, true));
    server.Pass();
    Finish(server, client, connection);
    CHECK(copy->target.Handle().IsNull());
    CHECK(client.replication.UnresolvedReferences() == 0);
}

// 놓지 못한 번호를 다시 쓴 객체가 큰 메시지로 오면, 앞 객체를 다 알리고 놓은 뒤에 새 객체를 만든다.
TEST(NetReplication_ReusedNumbersEndTheGroup) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 3});
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto writer = server.Make<ReplicatedWriter>();
    auto links = server.Make<ReplicatedLinks>();
    const NetObjectId writerId = Register(server, {.root = writer.Handle()});
    const NetObjectId id = Register(server, {.root = links.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ObjectHandle copy = client.replication.Find(id);
    auto pin = client.registry.PinForEncode(client.host.access, copy);
    REQUIRE(pin);
    {
        auto held = server.registry.Resolve<ReplicatedLinks>(server.access, links.Handle());
        REQUIRE(held);
        REQUIRE(server.registry.AddReference(server.access, links.Handle(),
                                             server.Get(links).members, writer.Handle()));
    }

    server.replication.StopReplication(id, server.context);
    server.Pass();
    Finish(server, client, connection);
    CHECK(client.host.detached == 0);

    auto big = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(big).order.TryPushBack(value));
    }

    const NetObjectId bigId = Register(server, {.root = big.Handle()});
    REQUIRE(bigId.Index() == id.Index());
    uint32 notices = 0;
    bool before = true;
    REQUIRE(client.registry.TrySubscribeAll(
        client.host.access, copy,
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notices;
            before = before && client.replication.Find(id) == copy &&
                     client.replication.Find(bigId).IsNull() && client.host.detached == 0;
        })));
    pin.Value().Reset();
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(server.stats.Total(StatReplLargeRecords) == 1);
    CHECK((notices == 1 && before && client.host.detached == 1));
    CHECK(!client.replication.Find(bigId).IsNull());
    CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
    auto kept = client.registry.Resolve<ReplicatedLinks>(client.host.access, copy);
    REQUIRE(kept);
    const ReplicatedLinks& left = *kept.Value().Get().Value();
    CHECK((left.members.Size() == 1 && left.members[0] == client.replication.Find(writerId)));
}

// 번호를 다시 쓴 생성을 메모리가 없어 읽다 말아도, 앞 객체는 한 번 놓고 새 객체는 다시 받는다.
TEST(NetReplication_ReusedNumbersSurviveFailedReads) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 failures = 0;
    uint32 afterwards = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto next = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
        REQUIRE(copy != nullptr);
        auto pin = client.registry.PinForEncode(client.host.access, client.replication.Find(id));
        REQUIRE(pin);
        REQUIRE(server.Get(root).SetSpeed(3));
        server.replication.StopReplication(id, server.context);
        server.Pass();
        Finish(server, client, connection);
        pin.Value().Reset();
        REQUIRE((server.Get(next).AddMark(5) && server.Get(next).AddMark(6)));
        const NetObjectId nextId = Register(server, {.root = next.Handle()});
        server.Pass();
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        REQUIRE(packet.itemCount == 1);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(client, packet.Body());
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += error == ErrorCode::OutOfMemory ? 1 : 0;
        afterwards += error == ErrorCode::OutOfMemory && client.host.detached == 1 ? 1 : 0;
        Resolve(server, connection, packet, error == ErrorCode::None);
        Finish(server, client, connection);
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK((client.host.detached == 1 && client.host.destroyed == 0 && copy->speed == 3));
        CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
        CHECK(HasConverged(server, client, connection, One(nextId)));
    }

    CHECK((failures > 0 && afterwards > 0));
}

// 저장 중이라 쓰지 못하는 동안 떼어 내기, 파괴와 번호 재사용, 구성의 변화가 온다.
TEST(NetReplication_PinnedObjectsStillEnd) {
    ReplicationTypes types;
    enum class End {
        Detached,
        Destroyed,
        Reused,
        PartRemoved
    };
    for (const End end : {End::Detached, End::Destroyed, End::Reused, End::PartRemoved}) {
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types, {.maxObjects = 2});
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
        REQUIRE(copy != nullptr);
        auto pin = client.registry.PinForEncode(client.host.access, client.replication.Find(id));
        REQUIRE(pin);
        REQUIRE(server.Get(root).SetSpeed(3));
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((copy->speed == 0 && client.replication.ApplyPending(client.context, 0) == 1));
        if (end == End::Detached) {
            server.replication.StopReplication(id, server.context);
            server.Pass();
            Finish(server, client, connection);
            CHECK((client.host.detached == 0 && copy->speed == 0));
            pin.Value().Reset();
            CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            CHECK((client.host.detached == 1 && copy->speed == 3));
        } else if (end == End::PartRemoved) {
            REQUIRE(server.replication.RemoveSubobject(part.Handle()));
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK((client.host.subobjectsDestroyed == 1 && copy->speed == 0));
            pin.Value().Reset();
            CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            CHECK(HasConverged(server, client, connection, One(id)));
        } else {
            server.replication.Unregister(id);
            Finish(server, client, connection);
            CHECK((client.host.destroyed == 1 && client.replication.ObjectCount() == 0));
            CHECK(client.replication.ApplyPending(client.context, 0) == 0);
            if (end == End::Reused) {
                auto next = server.Make<ReplicatedWriter>();
                const NetObjectId nextId = Register(server, {.root = next.Handle()});
                REQUIRE(nextId.Index() == id.Index());
                server.Pass();
                (void)Deliver(server, client, connection);
                CHECK(HasConverged(server, client, connection, One(nextId)));
            }

            pin.Value().Reset();
        }
    }
}

// 떼어 내기 뒤의 레코드가 실패해 frame을 다시 받아도 떼어 낸 것은 한 번이다.
TEST(NetReplication_DetachesAreNotRepeatedWithTheFrame) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 failures = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        auto other = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        (void)Deliver(server, client, connection);
        server.replication.StopReplication(id, server.context);
        server.Pass();
        REQUIRE(server.Get(other).AddMark(5));
        const NetObjectId otherId = Register(server, {.root = other.Handle()});
        server.Pass();
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        REQUIRE(packet.itemCount == 2);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(client, packet.Body());
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += error == ErrorCode::OutOfMemory ? 1 : 0;
        Resolve(server, connection, packet, error == ErrorCode::None);
        Finish(server, client, connection);
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK((client.host.detached == 1 && client.host.destroyed == 0));
        CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
        CHECK(HasConverged(server, client, connection, One(otherId)));
    }

    CHECK(failures > 0);
}

// 오래 미루는 객체는 한 번 알리고, 풀린 뒤 다시 밀리면 또 알린다. 받은 frame의 수는 세지 않고,
// 함께 밀린 것은 한 번에 알린다.
TEST(NetReplication_ObjectsThatKeepWaitingAreReportedOnce) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    constexpr usize Count = 20;
    constexpr uint64 Millisecond = 1'000'000;
    constexpr uint64 Limit = 5'000 * Millisecond;
    RootRef<ReplicatedWriter> roots[Count];
    NetObjectId ids[Count];
    for (usize index = 0; index < Count; ++index) {
        roots[index] = server.Make<ReplicatedWriter>();
        ids[index] = Register(server, {.root = roots[index].Handle()});
    }

    LogCounter logs(types.allocator);
    client.host.spawnError = ErrorCode::Busy;
    server.Pass();
    (void)Deliver(server, client, connection);
    // 처음 물은 때부터 센다. 횟수와는 무관하다.
    const uint64 start = 77 * Millisecond;
    for (uint32 round = 0; round < 1'000; ++round) {
        CHECK(client.replication.ApplyPending(client.context, start) == Count);
    }

    // 멈추지 않고 그때까지 돈다. 마지막 수신 단계에 남은 수를 돌려준다.
    uint64 lastNs = start;
    const auto applyUntil = [&](uint64 endNs) noexcept {
        while (lastNs + 200 * Millisecond < endNs) {
            lastNs += 200 * Millisecond;
            (void)client.replication.ApplyPending(client.context, lastNs);
        }

        lastNs = endNs;
        return client.replication.ApplyPending(client.context, endNs);
    };
    CHECK(applyUntil(start + Limit - 1) == Count);

    for (int32 value = 1; value < 10; ++value) {
        REQUIRE(server.Get(roots[0]).SetSpeed(value));
        server.Pass();
        (void)Deliver(server, client, connection);
    }

    CHECK(logs.warnings == 0);
    uint64 now = start + Limit;
    for (uint32 round = 0; round < 4; ++round, now += Limit) {
        CHECK(applyUntil(now) == Count);
        CHECK(logs.warnings == 1);
    }

    client.host.spawnError = ErrorCode::None;
    CHECK(client.replication.ApplyPending(client.context, now) == 0);
    auto pin = client.registry.PinForEncode(client.host.access, client.replication.Find(ids[0]));
    REQUIRE(pin);
    REQUIRE(server.Get(roots[0]).SetSpeed(1));
    server.Pass();
    (void)Deliver(server, client, connection);
    // 앞의 기다림과 이어 세지 않는다.
    CHECK(client.replication.ApplyPending(client.context, now) == 1);
    CHECK(applyUntil(now + Limit - 1) == 1);
    CHECK(logs.warnings == 1);
    CHECK(applyUntil(now + Limit) == 1);
    CHECK(applyUntil(now + 3 * Limit) == 1);
    CHECK(logs.warnings == 2);
    pin.Value().Reset();
    CHECK(client.replication.ApplyPending(client.context, now + 3 * Limit) == 0);
    CHECK((HasConverged(server, client, connection, ids) && logs.errors == 0));
}

// 게임이 먼저 없앤 객체에 온 값은 버리고 센다.
TEST(NetReplication_ValuesOfLostObjectsAreCounted) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    client.host.Lose(client.replication.Find(id));
    REQUIRE((server.Get(root).SetSpeed(1) && server.Get(root).SetGold(2)));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.stats.Total(StatReplApplyDropped) == 1);
    CHECK(
        (client.stats.Total(StatReplApplyRetry) == 0 && server.replication.IsSettled(connection)));
}

// 받는 쪽의 타입이 새 revision이 되어도 값은 이어서 쓰인다.
TEST(NetReplication_ReloadedClientObjectsKeepReceiving) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriterChild>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(types.types.RegisterRevision(types.childToken,
                                         GeneratedType<ReplicatedWriterChild>::Schema(),
                                         GeneratedType<ReplicatedWriterChild>::Ops()));
    auto next = types.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
    REQUIRE(next);
    REQUIRE(client.registry.ReplaceRevision(client.host.access, client.replication.Find(id),
                                            next.Value()));
    REQUIRE((server.Get(root).SetSpeed(4) && server.Get(root).AddMark(6)));
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedWriterChild* copy = client.Get<ReplicatedWriterChild>(id);
    REQUIRE(copy != nullptr);
    CHECK((copy->speed == 4 && copy->marks.Size() == 1));
    CHECK(HasConverged(server, client, connection, One(id)));
}

// 읽다가 메모리가 모자란 레코드를 다시 받기 전에 구성이 또 바뀌어도 맞춰진다.
TEST(NetReplication_PartsMayChangeAfterFailedReads) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed && attempt < 200; ++attempt) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        auto base = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = base.Handle()}};
        const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
        server.Pass();
        (void)Deliver(server, client, connection);

        RootRef<ReplicatedWriter> extras[4];
        for (usize index = 0; index < 3; ++index) {
            extras[index] = server.Make<ReplicatedWriter>();
            REQUIRE(server.Get(extras[index]).AddMark(static_cast<int32>(index)));
            REQUIRE(server.replication.AddSubobject(id, extras[index].Handle(), server.context));
        }

        REQUIRE(server.Get(root).order.TryPushBack(4));
        server.Pass();
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(client, packet.Body());
        failing.DisableFailure();
        CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
        failed = error != ErrorCode::None;
        failures += failed ? 1 : 0;
        Resolve(server, connection, packet, !failed);

        REQUIRE(server.replication.RemoveSubobject(base.Handle()));
        REQUIRE(server.replication.RemoveSubobject(extras[1].Handle()));
        extras[3] = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(extras[3]).SetSpeed(7));
        REQUIRE(server.replication.AddSubobject(id, extras[3].Handle(), server.context));
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(HasConverged(server, client, connection, One(id)));
        const ReplicatedWriter* last = client.Get<ReplicatedWriter>(id, 4);
        CHECK((last != nullptr && last->speed == 7));
    }

    CHECK((!failed && failures > 3));
}

// 월드를 바꾸면 복제를 새로 만든다. 앞 월드의 객체는 같은 번호를 받아도 그대로 남고, 만들기를
// 기다리던 것은 생기지 않는다.
TEST(NetReplication_ReplacedWorldsLeaveTheOldObjects) {
    ReplicationTypes types;
    ServerSide old(types);
    ServerSide next(types, {.worldEpoch = 1});
    ClientSide client(types);
    const uint32 oldConnection = Connect(old);
    auto kept = old.Make<ReplicatedWriter>();
    REQUIRE(old.Get(kept).SetSpeed(3));
    const NetObjectId id = Register(old, {.root = kept.Handle()});
    old.Pass();
    (void)Deliver(old, client, oldConnection);
    const ObjectHandle copy = client.replication.Find(id);
    auto waiting = old.Make<ReplicatedWriter>();
    (void)Register(old, {.root = waiting.Handle()});
    old.Pass();
    client.host.spawnError = ErrorCode::Busy;
    (void)Deliver(old, client, oldConnection);
    CHECK((client.replication.ObjectCount() == 2 && client.host.spawned == 1));
    client.host.spawnError = ErrorCode::None;
    REQUIRE(old.Get(kept).SetSpeed(4));
    old.Pass();
    TestPacket late;
    WritePacket(old, oldConnection, late);

    DestroyAt(&client.replication);
    InitializeAt<NetClientReplication>(&client.replication, client.registry, client.host.access,
                                       client.host, types.table,
                                       NetClientReplicationDesc{.worldEpoch = 1});
    CHECK(ReadPacket(client, late.Body()) == ErrorCode::None);
    CHECK((client.stats.Total(StatReplEpochSkipped) == 1 && client.host.spawned == 1));
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);

    const uint32 connection = Connect(next);
    auto root = next.Make<ReplicatedWriter>();
    REQUIRE(next.Get(root).SetSpeed(9));
    CHECK(Register(next, {.root = root.Handle()}) == id);
    next.Pass();
    (void)Deliver(next, client, connection);
    CHECK((HasConverged(next, client, connection, One(id)) && client.host.spawned == 2));
    CHECK((!client.replication.Find(id).IsNull() && !(client.replication.Find(id) == copy)));
    auto before = client.registry.Resolve<ReplicatedWriter>(client.host.access, copy);
    REQUIRE(before);
    CHECK((before.Value().Get().Value()->speed == 3 && client.host.destroyed == 0));
}

// 놓기를 기다리는 동안 서버가 그 번호를 새 객체에 쓰고, 그 생성을 잃은 채 파괴만 온다. 파괴에는
// 세대가 없지만 남길 객체를 건드리지 않는다.
TEST(NetReplication_DestroysOfUnseenObjectsLeaveTheKeptOnes) {
    ReplicationTypes types;
    for (const bool outOfScope : {false, true}) {
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        (void)Deliver(server, client, connection);
        const ObjectHandle copy = client.replication.Find(id);
        auto pin = client.registry.PinForEncode(client.host.access, copy);
        REQUIRE(pin);
        REQUIRE(server.Get(root).SetSpeed(6));
        server.replication.StopReplication(id, server.context);
        server.Pass();
        (void)Deliver(server, client, connection);
        (void)Deliver(server, client, connection);
        CHECK((server.replication.AwaitingReuse() == 0 && client.host.detached == 0));

        auto next = server.Make<ReplicatedWriter>();
        const NetObjectId reused = Register(
            server,
            {.root = next.Handle(), .filter = NetObjectFilter::OwnerOnly, .owner = connection});
        CHECK((reused.Index() == id.Index() && reused.Generation() != id.Generation()));
        server.Pass();
        TestPacket create;
        WritePacket(server, connection, create);
        CHECK(create.itemCount == 1);
        if (outOfScope) {
            REQUIRE(server.replication.SetOwner(reused, 0));
        } else {
            server.replication.Unregister(reused);
        }

        Resolve(server, connection, create, false);
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(client.stats.Total(StatReplDestroyIgnored) >= 1);
        CHECK((client.host.destroyed == 0 && client.host.detached == 0));

        pin.Value().Reset();
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK((client.host.detached == 1 && client.host.lastDetached == copy));
        auto kept = client.registry.Resolve<ReplicatedWriter>(client.host.access, copy);
        REQUIRE(kept);
        CHECK((kept.Value().Get().Value()->speed == 6 && client.host.destroyed == 0));
        CHECK(client.stats.Total(StatReplDetachedUnfinished) == 0);
    }
}

} // namespace net_replication_waiting_tests_file
} // namespace rocks::net::test
