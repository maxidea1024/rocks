#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcOutbox.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 레벨에 놓인 Actor의 RPC다(Docs/Design/GameNetworking 6.54·6.55·8.15절).
namespace rocks::net::test::net_world_rpc_tests_file {

using world_fixture::RpcActor;

namespace {

// 레벨에 RpcActor가 하나 더 놓여 있다.
struct RpcLevelLink : LevelLink {
    RpcLevelLink() noexcept : LevelLink(&AddActor), logs(server.allocator) {
    }

    static void AddActor(World& author, SavedLevel& saved, ObjectHandle level) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = author.SpawnActor<RpcActor>(params);
        REQUIRE(actor);
        CHECK(author.With<Actor>(actor.Value(),
                                 [](Actor& value) noexcept { return value.SetReplicated(true); }));
        saved.extra = author.GetEntityId(actor.Value());
    }

    ObjectHandle SpeakerThere() noexcept {
        return Server().FindActorByEntityId(saved.extra);
    }

    ObjectHandle SpeakerHere() noexcept {
        return Client().FindActorByEntityId(saved.extra);
    }

    NetRpcDrop Shout(int32 amount) noexcept {
        const void* const arguments[] = {&amount};
        return Submit("RpcActor::Shout", arguments);
    }

    // 패킷에 들어가지 않는 것이다.
    NetRpcDrop Spread(int32 amount) noexcept {
        Array<uint8> bytes(server.allocator);
        CHECK(bytes.TryResize(12'000));
        for (usize at = 0; at < bytes.Size(); ++at) {
            bytes[at] = RpcActor::ByteOf(amount, at);
        }

        const void* const arguments[] = {&amount, &bytes};
        return Submit("RpcActor::Spread", arguments);
    }

    NetRpcDrop Submit(StringView rpc, Span<const void* const> arguments) noexcept {
        const NetServerReplication& replication = server.Server();
        const NetObjectPart* part =
            replication.PartOf({.object = replication.Find(SpeakerThere())});
        const Span<const NetRpcSchema> rpcs = part != nullptr
                                                  ? replication.Table().At(part->schema)->Rpcs()
                                                  : Span<const NetRpcSchema>();
        uint32 number = 0;
        while (number < rpcs.Size() && rpcs[number].FullName() != rpc) {
            ++number;
        }

        CHECK(number < rpcs.Size());
        if (number == rpcs.Size()) {
            return NetRpcDrop::NotRegistered;
        }

        return server.Server().Rpcs().Submit(SpeakerThere(), number, arguments, 0).drop;
    }

    // 이쪽에서 돈 수다. 없으면 0이다.
    uint32 Heard() noexcept {
        uint32 heard = 0;
        (void)Client().With<RpcActor>(SpeakerHere(),
                                      [&](RpcActor& value) noexcept { heard = value.shouts; });
        return heard;
    }

    NetTouch Touch() noexcept {
        return server.Server().TouchOf(server.Find(SpeakerThere()));
    }

    GameLogCounter logs;
};

} // namespace

// 저장된 그대로라 보내지 않던 Actor다. 부르면 손댄 것이 되고 회차부터 받는다.
TEST(NetWorldRpc_UntouchedActorsHear) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK((link.Touch() == NetTouch::None && !link.SpeakerHere().IsNull()));
    CHECK(link.Shout(1) == NetRpcDrop::None);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    CHECK(link.Touch() == NetTouch::Rpc);
    link.Settle();
    CHECK((link.Heard() == 2 && link.server.Server().IsSettled(link.connection)));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK(IsQuiet(link.logs));
}

// 처음 부른 것이 크다. 번호와 회차가 먼저 가고 메시지는 그 뒤에 간다.
TEST(NetWorldRpc_TheFirstCallMayBeLarge) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK((link.Touch() == NetTouch::None && !link.SpeakerHere().IsNull()));
    CHECK((link.Spread(3) == NetRpcDrop::None && link.Shout(4) == NetRpcDrop::None));
    CHECK(link.Touch() == NetTouch::Rpc);
    for (uint32 pass = 0;
         pass < 10 && link.server.Server().Rpcs().PendingCalls(link.connection) != 0; ++pass) {
        link.Settle();
    }

    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK(link.Client().With<RpcActor>(link.SpeakerHere(), [](RpcActor& value) noexcept {
        CHECK((value.spreads == 1 && value.shouts == 1 && value.wrongBytes == 0));
        CHECK(value.lastAmount == 4);
    }));
    CHECK(IsQuiet(link.logs));
}

// 서버가 레벨을 올렸고 이쪽은 아직이다. 받을 수 없는 연결에는 쌓아 두지 않는다.
TEST(NetWorldRpc_CallsBeforeTheLevelHaveNoListener) {
    RpcLevelLink link;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    CHECK(link.Shout(1) == NetRpcDrop::NoRecipient);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK(link.Heard() == 0);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    link.Settle();
    CHECK((link.Heard() == 1 && IsQuiet(link.logs)));
}

// 번호를 보냈지만 도착했는지 아직 모른다. 부른 것은 그 뒤에 돈다.
TEST(NetWorldRpc_CallsWaitForTheNumber) {
    RpcLevelLink link;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    REQUIRE(!link.OpenClient().IsNull());
    {
        DirectReports reports(link.server, link.connection);
        link.client.receiver->SendLevelReports(reports, true);
    }

    link.server.Send();
    DirectMessages messages(link.client, link.server.allocator);
    link.server.replication->SendMessages(link.connection, messages);
    REQUIRE(!messages.delivered.IsEmpty());
    const NetObjectId id = link.server.Find(link.SpeakerThere());
    CHECK(link.server.Server().RpcPeerOf(link.connection, id).state == NetRecordState::Binding);
    CHECK((link.Shout(1) == NetRpcDrop::None && link.Shout(2) == NetRpcDrop::None));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 2);
    for (const uint32 sequence : messages.delivered) {
        link.server.Server().OnMessageDelivered(link.connection, sequence);
    }

    link.Settle();
    CHECK((link.Heard() == 2 && IsQuiet(link.logs)));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
}

// 번호를 보내는 사이에 없앤 Actor다. 클라이언트의 레벨에 있던 그 Actor가 듣고 없어진다.
TEST(NetWorldRpc_ActorsMayEndBeforeTheNumberArrives) {
    RpcLevelLink link;
    struct Heard {
        Heard() noexcept {
            world_fixture::SetRpcHook(
                [](Object&, void* user) noexcept { ++static_cast<Heard*>(user)->calls; }, this);
        }

        ~Heard() {
            world_fixture::SetRpcHook(nullptr, nullptr);
        }

        uint32 calls = 0;
    } heard;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    REQUIRE(!link.OpenClient().IsNull());
    {
        DirectReports reports(link.server, link.connection);
        link.client.receiver->SendLevelReports(reports, true);
    }

    link.server.Send();
    DirectMessages messages(link.client, link.server.allocator);
    link.server.replication->SendMessages(link.connection, messages);
    const NetObjectId id = link.server.Find(link.SpeakerThere());
    REQUIRE(link.server.Server().RpcPeerOf(link.connection, id).state == NetRecordState::Binding);
    CHECK(link.Shout(1) == NetRpcDrop::None);
    CHECK(link.Shout(2) == NetRpcDrop::None);
    CHECK(link.Server().DestroyActor(link.SpeakerThere()));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 2);
    for (const uint32 sequence : messages.delivered) {
        link.server.Server().OnMessageDelivered(link.connection, sequence);
    }

    link.Settle();
    CHECK((heard.calls == 2 && link.SpeakerHere().IsNull()));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);
    CHECK((link.error == ErrorCode::None && IsQuiet(link.logs)));
}

// 이쪽이 레벨을 내린 것을 서버가 아직 모른다. 온 것은 버리고, 다시 올리면 새 회차로 듣는다.
TEST(NetWorldRpc_CallsForAnUnloadedLevelAreDropped) {
    RpcLevelLink link;
    link.OpenBoth();
    link.Settle();
    CHECK(link.Shout(1) == NetRpcDrop::None);
    link.Settle();
    REQUIRE(link.Heard() == 1);

    CHECK(link.Shout(2) == NetRpcDrop::None);
    HeldPacket flying;
    link.server.Frame();
    link.Hold(flying);
    CHECK(link.Shout(3) == NetRpcDrop::None);
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    link.client.Frame();
    CHECK(link.Resolve(flying, true));
    link.Settle();
    CHECK((link.SpeakerHere().IsNull() && link.error == ErrorCode::None));
    CHECK(link.server.Server().Rpcs().PendingCalls(link.connection) == 0);

    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK(link.Heard() == 0);
    CHECK(link.Shout(4) == NetRpcDrop::None);
    link.Settle();
    CHECK((link.Heard() == 1 && IsQuiet(link.logs)));
}

} // namespace rocks::net::test::net_world_rpc_tests_file
