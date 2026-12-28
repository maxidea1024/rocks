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
        const NetServerReplication& replication = server.Server();
        const NetObjectPart* part =
            replication.PartOf({.object = replication.Find(SpeakerThere())});
        const Span<const NetRpcSchema> rpcs = part != nullptr
                                                  ? replication.Table().At(part->schema)->Rpcs()
                                                  : Span<const NetRpcSchema>();
        uint32 number = 0;
        while (number < rpcs.Size() && rpcs[number].FullName() != "RpcActor::Shout") {
            ++number;
        }

        CHECK(number < rpcs.Size());
        if (number == rpcs.Size()) {
            return NetRpcDrop::NotRegistered;
        }

        const void* const arguments[] = {&amount};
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

// 서버가 레벨을 올렸고 이쪽은 아직이다. 부른 것은 레벨을 올린 뒤에 돈다.
TEST(NetWorldRpc_CallsWaitForTheLevel) {
    RpcLevelLink link;
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    const NetRpcDrop drop = link.Shout(1);
    link.Settle();
    CHECK(link.Heard() == 0);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    // 레벨이 열린 연결이 아니면 받을 사람이 없는 것이고, 기다린다고 했으면 꼭 돈다.
    CHECK((drop == NetRpcDrop::None || drop == NetRpcDrop::NoRecipient));
    CHECK(link.Heard() == (drop == NetRpcDrop::None ? 1 : 0));
    CHECK(link.Shout(2) == NetRpcDrop::None);
    link.Settle();
    CHECK(link.Heard() == (drop == NetRpcDrop::None ? 2 : 1));
    CHECK(IsQuiet(link.logs));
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
