#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetInputReferences.h>

// 입력에 든 객체 참조를 두 쪽이 번호로 주고받는 것의 시험이다(Docs/Design/GameNetworking 9.19절).
namespace rocks::net::test {
namespace net_input_references_tests_file {

using namespace reflection_fixture;

struct Sides {
    explicit Sides(ReplicationTypes& types) noexcept
        : bed(types), object(bed.Add<RpcCommands>()),
          client(bed.client.replication, bed.client.registry, bed.client.host.access),
          server(bed.server.replication, bed.connection, bed.server.registry, bed.server.access) {
    }

    ObjectHandle Here(NetObjectId id) noexcept {
        return bed.client.replication.Find(id);
    }

    // 클라이언트가 쓰고 서버가 읽은 것이다.
    NetObjectReference Carry(const NetObjectReference& reference) noexcept {
        uint8 bytes[16]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        client.WriteObject(writer, reference);
        CHECK(writer.BitPosition() <= NetMaxReferenceBits);
        NetBitReader reader(writer.View());
        const auto read = server.ReadObject(reader);
        CHECK((read && !reader.HasFailed()));
        return read ? read.Value() : NetObjectReference{};
    }

    RpcBed bed;
    RpcObject<RpcCommands> object;
    NetInputClientReferences client;
    NetInputServerReferences server;
};

TEST(NetInputReferences_NumbersMeanTheSameObjectOnBothSides) {
    ReplicationTypes types;
    Sides sides(types);
    const ObjectHandle here = sides.Here(sides.object.id);
    const ObjectHandle there = sides.object.root.Handle();
    const auto sent = sides.client.FindObject(here, false);
    REQUIRE(sent);
    CHECK(sent.Value().object == sides.object.id);
    const auto known = sides.server.FindObject(there, false);
    REQUIRE(known);
    CHECK(known.Value() == sent.Value());

    const NetObjectReference received = sides.Carry(sent.Value());
    CHECK(received == sent.Value());
    CHECK(sides.server.ObjectOf(received, TypeIdOf<RpcCommands>()).Value() == there);
    CHECK(sides.server.ObjectOf(received, {}).Value() == there);
    CHECK(sides.client.ObjectOf(received, TypeIdOf<RpcCommands>()).Value() == here);
    // 타입이 맞지 않는 것은 위반이 아니라 null이다.
    const auto other = sides.server.ObjectOf(received, TypeIdOf<ReplicatedWriter>());
    CHECK((other && other.Value().IsNull()));

    // 클라이언트도 자기가 쓴 것을 다시 읽는다.
    uint8 bytes[16]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    sides.client.WriteObject(writer, sent.Value());
    NetBitReader reader(writer.View());
    CHECK(sides.client.ReadObject(reader).Value() == sent.Value());
}

TEST(NetInputReferences_UnknownObjectsAreNull) {
    ReplicationTypes types;
    Sides sides(types);
    for (const ObjectHandle object : {ObjectHandle{}, sides.bed.player.Handle()}) {
        const auto found = sides.client.FindObject(object, true);
        CHECK((found && found.Value().IsNull()));
    }

    CHECK(sides.Carry({}).IsNull());
    for (NetInputReferences* side : {static_cast<NetInputReferences*>(&sides.server),
                                     static_cast<NetInputReferences*>(&sides.client)}) {
        const auto none = side->ObjectOf({}, {});
        CHECK((none && none.Value().IsNull()));
    }

    // 이 연결에 보이지 않는 것은 번호를 알아도 풀지 않는다.
    const auto hidden =
        sides.bed.Add<ReplicatedWriter>({.owned = false, .filter = NetObjectFilter::OwnerOnly});
    CHECK(sides.Here(hidden.id).IsNull());
    CHECK(sides.Carry({.object = hidden.id}).IsNull());

    // 읽은 뒤에 없어졌다.
    const NetObjectReference received = sides.Carry({.object = sides.object.id});
    CHECK(!received.IsNull());
    sides.bed.server.replication.Unregister(sides.object.id);
    const auto gone = sides.server.ObjectOf(received, {});
    CHECK((gone && gone.Value().IsNull()));
    CHECK(sides.Carry(received).IsNull());

    // 모자라는 것은 틀린 frame이다.
    const uint8 cut[] = {0x01};
    NetBitReader reader{Span<const uint8>(cut)};
    (void)sides.server.ReadObject(reader);
    CHECK(reader.HasFailed());
}

} // namespace net_input_references_tests_file
} // namespace rocks::net::test
