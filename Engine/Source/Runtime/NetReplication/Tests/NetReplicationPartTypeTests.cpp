#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// schema 표에 없는 타입의 subobject를 물려받은 타입으로 보내는 시험이다(Docs/Design/GameNetworking
// 6.35·7.9절, NetServerReplication::AddSubobject의 as).
namespace rocks::net::test {
namespace net_replication_part_type_tests_file {

using namespace reflection_fixture;

struct TypedPair {
    explicit TypedPair(ReplicationTypes& types, bool guards = false) noexcept
        : server(types, {.recordGuards = guards}), client(types, {.recordGuards = guards}) {
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
        root = server.Make<ReplicatedInventory>();
        auto made = server.replication.Register({.root = root.Handle()}, server.context);
        REQUIRE(made);
        id = made.Value();
        Send();
    }

    RootRef<ReplicatedLinks> MakeChild(int32 count) noexcept {
        auto made = server.registry.NewObject<ReplicatedLinks>(
            server.access, TypeIdOf<ReplicatedLinksChild>(), {}, {});
        CHECK(made);
        server.Get(made.Value()).spare.count = count;
        return Move(made.Value());
    }

    ErrorCode Add(ObjectHandle object, TypeId as) noexcept {
        const auto added = server.replication.AddSubobject(id, object, server.context, as);
        return added ? ErrorCode::None : added.Error();
    }

    void Send() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
    }

    TypeId TypeOfPart(usize part) noexcept {
        const ObjectHandle object =
            client.replication.Store().Object(client.replication.StateOf(id, part));
        const auto type = client.registry.AcquireType(client.host.access, object);
        return type ? type.Value().Id() : TypeId{};
    }

    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    RootRef<ReplicatedInventory> root;
    NetObjectId id{};
};

// 받는 쪽은 실제 타입을 만들고, 값은 물려받은 타입의 것이 간다.
TEST(NetPartType_PartsKeepTheirOwnType) {
    ReplicationTypes types;
    REQUIRE(types.table.Find(TypeIdOf<ReplicatedLinksChild>()) == NetSchemaTable::NotFound);
    for (const bool guards : {false, true}) {
        TypedPair pair(types, guards);
        auto child = pair.MakeChild(3);
        auto plain = pair.server.Make<ReplicatedLinks>();
        CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
        // 실제 타입이면 as를 주지 않은 것과 같다.
        CHECK(pair.Add(plain.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
        const Span<const NetObjectPart> parts = pair.server.replication.Parts(pair.id);
        REQUIRE(parts.Size() == 3);
        const auto typeOf = [&](ObjectHandle part) noexcept {
            return pair.server.replication.OwnTypeOf(pair.id, part);
        };
        CHECK(typeOf(child.Handle()) == TypeIdOf<ReplicatedLinksChild>());
        CHECK((typeOf(plain.Handle()) == TypeId{} && typeOf(pair.root.Handle()) == TypeId{}));
        CHECK(parts[1].schema == parts[2].schema);
        pair.Send();
        CHECK(pair.TypeOfPart(1) == TypeIdOf<ReplicatedLinksChild>());
        CHECK(pair.TypeOfPart(2) == TypeIdOf<ReplicatedLinks>());
        CHECK(pair.client.Get<ReplicatedLinks>(pair.id, 1)->spare.count == 3);
        CHECK((pair.client.host.subobjectsMade == 2 && pair.client.host.subobjectsFinished == 2));

        pair.server.Get(child).spare.count = 4;
        pair.server.Mark(child.Handle(), "spare");
        pair.Send();
        CHECK(pair.client.Get<ReplicatedLinks>(pair.id, 1)->spare.count == 4);

        // 구성이 다시 실려도 다시 만들지 않는다. 늦게 온 연결도 같은 타입을 만든다.
        REQUIRE(pair.server.replication.RemoveSubobject(plain.Handle()));
        pair.Send();
        CHECK((pair.client.host.subobjectsMade == 2 && pair.client.host.subobjectsDestroyed == 1));
        ClientSide late(types, {.recordGuards = guards});
        auto connection = pair.server.replication.AddConnection(0);
        REQUIRE(connection);
        (void)Deliver(pair.server, late, connection.Value());
        const ReplicatedLinks* copy = late.Get<ReplicatedLinks>(pair.id, 1);
        REQUIRE(copy != nullptr);
        CHECK(copy->spare.count == 4);
        const auto type = late.registry.AcquireType(
            late.host.access,
            late.replication.Store().Object(late.replication.StateOf(pair.id, 1)));
        CHECK((type && type.Value().Id() == TypeIdOf<ReplicatedLinksChild>()));

        REQUIRE(pair.server.replication.RemoveSubobject(child.Handle()));
        pair.Send();
        CHECK((pair.client.host.subobjectsDestroyed == 2 &&
               pair.client.replication.Store().Count() == 1));
    }
}

// 앞의 부분을 빼 번호가 당겨져도 저마다의 타입이다. 뺀 것의 타입은 남지 않는다.
TEST(NetPartType_TypesFollowTheirParts) {
    ReplicationTypes types;
    TypedPair pair(types);
    const TypeId as = TypeIdOf<ReplicatedLinks>();
    const TypeId own = TypeIdOf<ReplicatedLinksChild>();
    auto first = pair.MakeChild(1);
    auto plain = pair.server.Make<ReplicatedLinks>();
    auto second = pair.MakeChild(2);
    const auto typeOf = [&](const auto& part) noexcept {
        return pair.server.replication.OwnTypeOf(pair.id, part.Handle());
    };
    CHECK((pair.Add(first.Handle(), as) == ErrorCode::None &&
           pair.Add(plain.Handle(), as) == ErrorCode::None &&
           pair.Add(second.Handle(), as) == ErrorCode::None));
    pair.Send();
    REQUIRE(pair.server.replication.RemoveSubobject(first.Handle()));
    CHECK((typeOf(first) == TypeId{} && typeOf(plain) == TypeId{} && typeOf(second) == own));
    ClientSide late(types);
    auto connection = pair.server.replication.AddConnection(0);
    REQUIRE(connection);
    pair.server.Pass();
    (void)Deliver(pair.server, late, connection.Value());
    const auto made = [&](usize part) noexcept {
        const auto type = late.registry.AcquireType(
            late.host.access,
            late.replication.Store().Object(late.replication.StateOf(pair.id, part)));
        return type ? type.Value().Id() : TypeId{};
    };
    CHECK((made(1) == as && made(2) == own));
    CHECK((pair.Add(first.Handle(), as) == ErrorCode::None && typeOf(first) == own));
    // 끝내는 객체를 처음 받는 연결은 없지만, 받던 연결의 구성에는 끝까지 실린다.
    pair.server.replication.StopReplication(pair.id, pair.server.context);
    pair.Send();
    CHECK(pair.client.host.subobjectsMade == 4);
}

// 더하다 어디에서 실패해도 부분도 타입도 남지 않고, 다시 하면 된다.
TEST(NetPartType_FailedAddsLeaveNoType) {
    ReplicationTypes types;
    uint32 failures = 0;
    bool wasReached = true;
    for (uint64 attempt = 1; wasReached; ++attempt) {
        rocks::test::NFailAllocator failing(types.allocator);
        ScopedNetAllocatorOverride memory(failing);
        TypedPair pair(types);
        auto child = pair.MakeChild(1);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>());
        wasReached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (error != ErrorCode::None) {
            ++failures;
            CHECK(error == ErrorCode::OutOfMemory);
            CHECK(pair.server.replication.Parts(pair.id).Size() == 1);
            CHECK(pair.server.replication.OwnTypeOf(pair.id, child.Handle()) == TypeId{});
            CHECK(pair.server.replication.Find(child.Handle()).IsNull());
            CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
        }

        pair.Send();
        CHECK(pair.TypeOfPart(1) == TypeIdOf<ReplicatedLinksChild>());
    }

    CHECK(failures > 2);
}

// 빠지는 필드가 있거나 남의 타입이면 거절하고 아무것도 바꾸지 않는다.
TEST(NetPartType_WrongTypesAreRejected) {
    ReplicationTypes types;
    TypedPair pair(types);
    const usize states = pair.server.replication.Store().Count();
    const auto refused = [&](ObjectHandle object, TypeId as) noexcept {
        const ErrorCode error = pair.Add(object, as);
        CHECK((pair.server.replication.Parts(pair.id).Size() == 1 &&
               pair.server.replication.Store().Count() == states));
        CHECK(pair.server.replication.Find(object).IsNull());
        return error;
    };
    auto child = pair.MakeChild(1);
    auto writer = pair.server.Make<ReplicatedWriterChild>();
    // 표에 없다.
    CHECK(refused(child.Handle(), {}) == ErrorCode::NotFound);
    CHECK(refused(child.Handle(), TypeIdOf<ReplicatedLinksChild>()) == ErrorCode::NotFound);
    // 물려받지 않았거나 모르는 타입이다.
    CHECK(refused(child.Handle(), TypeIdOf<ReplicatedWriter>()) == ErrorCode::InvalidArgument);
    CHECK(refused(child.Handle(), TypeId{1, 2}) == ErrorCode::InvalidArgument);
    // 더한 복제 필드가 있다.
    CHECK(refused(writer.Handle(), TypeIdOf<ReplicatedWriter>()) == ErrorCode::InvalidArgument);
    CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
    CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::AlreadyExists);
}

// 받는 쪽에 그 타입이 없거나, 이름이 같은 다른 타입을 만들었다. 그 부분만 없고 나머지는 계속
// 받는다.
TEST(NetPartType_UnknownTypesAreDroppedOnce) {
    ReplicationTypes types;
    for (const bool wrong : {false, true}) {
        TypedPair pair(types);
        if (wrong) {
            pair.client.host.wrongType = TypeIdOf<ReplicatedLinks>();
        } else {
            pair.client.host.refusedType = TypeIdOf<ReplicatedLinksChild>();
        }

        LogCounter logs(types.allocator);
        auto child = pair.MakeChild(1);
        CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
        pair.Send();
        CHECK((logs.errors == 1 && pair.client.Get<ReplicatedLinks>(pair.id, 1) == nullptr));
        CHECK(pair.client.host.subobjectsMade == pair.client.host.subobjectsDestroyed);
        pair.server.Get(child).spare.count = 5;
        pair.server.Mark(child.Handle(), "spare");
        pair.server.Get(pair.root).coins = 6;
        pair.server.Mark(pair.root.Handle(), "coins");
        pair.Send();
        CHECK(pair.client.Get<ReplicatedInventory>(pair.id)->coins == 6);
        CHECK((logs.errors == 1 &&
               pair.client.replication.ApplyPending(pair.client.context, 0) == 0));
    }
}

// 타입을 다시 읽어도 물려받은 타입으로 이어서 보낸다.
TEST(NetPartType_ReloadedPartsKeepTheirSchema) {
    ReplicationTypes types;
    TypedPair pair(types);
    auto child = pair.MakeChild(1);
    CHECK(pair.Add(child.Handle(), TypeIdOf<ReplicatedLinks>()) == ErrorCode::None);
    pair.Send();
    REQUIRE(types.types.RegisterRevision(types.linksChildToken,
                                         GeneratedType<ReplicatedLinksChild>::Schema(),
                                         GeneratedType<ReplicatedLinksChild>::Ops()));
    auto next = types.types.Acquire(TypeIdOf<ReplicatedLinksChild>());
    REQUIRE(next);
    const ObjectHandle copy =
        pair.client.replication.Store().Object(pair.client.replication.StateOf(pair.id, 1));
    REQUIRE(pair.server.registry.ReplaceRevision(pair.server.access, child.Handle(), next.Value()));
    REQUIRE(pair.client.registry.ReplaceRevision(pair.client.host.access, copy, next.Value()));
    CHECK(pair.server.replication.Find(child.Handle()) == pair.id);
    pair.server.Get(child).spare.count = 7;
    pair.server.Mark(child.Handle(), "spare");
    pair.Send();
    CHECK((pair.client.host.subobjectsMade == 1 && pair.client.host.subobjectsDestroyed == 0));
    CHECK(pair.client.Get<ReplicatedLinks>(pair.id, 1)->spare.count == 7);
}

} // namespace net_replication_part_type_tests_file
} // namespace rocks::net::test
