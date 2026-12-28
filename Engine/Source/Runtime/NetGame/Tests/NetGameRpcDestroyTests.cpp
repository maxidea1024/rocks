#include "NetGameRpcTestSupport.h"
#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <World/Actor.generated.h>

// 없어지는 Actor가 마지막으로 부른 RPC를 두 엔진으로 본다(Docs/Design/GameNetworking 8.15절의
// "파괴와 함께"). 레코드의 규칙은 NetReplication의 NetRpcEventDestroyTests가 본다.
namespace rocks::net::test::net_game_rpc_destroy_tests_file {

using namespace net_game_rpc;
using world_fixture::RpcMoment;

namespace {

// 서버의 Actor가 OnDestroy에서 부른다.
struct LastWords {
    LastWords() noexcept {
        world_fixture::SetRpcMomentHook(&LastWords::Hook, this);
    }

    ~LastWords() {
        world_fixture::SetRpcMomentHook(nullptr, nullptr);
    }

    LastWords(const LastWords&) = delete;
    LastWords& operator=(const LastWords&) = delete;

    static void Hook(RpcActor* actor, RpcComponent*, RpcMoment moment, void* user) noexcept {
        auto& self = *static_cast<LastWords*>(user);
        if (actor != nullptr && moment == RpcMoment::Destroy && actor->GetWorld().HasAuthority()) {
            ++self.calls;
            actor->SendShout(99);
            actor->SendFlash();
        }
    }

    uint32 calls = 0;
};

uint64 CallDrops(Games& games, NetRpcDrop why) noexcept {
    return Games::Drops(games.ServerStats(), NetRpcStage::Call, why);
}

} // namespace

// 부르고 바로 없앤 것과 OnDestroy에서 부른 것이 돈다. 폭발하고 사라지는 물건이 이렇게 쓴다.
TEST(NetGameRpcDestroy_LastCallsRunBeforeTheEnd) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    bodies.values = &values;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    const ObjectHandle here = games.Remote(actor);
    const LastWords words;
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(1); });
    CHECK(games.server.Current()->DestroyActor(actor));
    games.Run(10);
    REQUIRE(values.Size() == 2);
    CHECK((words.calls == 1 && values[0] == 1 && values[1] == 99));
    CHECK((!games.client.Current()->HasActor(here) && games.IsBalanced()));
    // 비신뢰 RPC는 객체와 함께 버린다.
    CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Send, NetRpcDrop::WithObject) == 1);
    CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
}

// 클라이언트가 아직 받지 못한 Actor다. 만들어진 적이 있는 연결에서만 돈다.
TEST(NetGameRpcDestroy_ShortLivedActorsAreQuiet) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const LastWords words;
    rules = &games.server.state;
    const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
    games.StepServer(); // 등록하고 한 번 보낸다
    CHECK(games.server.Current()->DestroyActor(actor));
    games.Run(10);
    CHECK((words.calls == 1 && games.IsBalanced()));
    CHECK((bodies.count <= 1 && logs.warnings == 0 && logs.errors == 0));
    CHECK(games.server.Host().ServerReplication()->Rpcs().PendingCalls(LinkAt(games.server, 0)) ==
          0);
}

// 레벨을 내린다. 클라이언트도 그 레벨을 내리므로 보낼 곳이 없다. 게임의 잘못이 아니다.
TEST(NetGameRpcDestroy_LevelsTakeTheirCallsWithThem) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    TypeRegistry& types = games.server.engine->Types();
    SavedLevel saved(
        NetAllocator(), types,
        [](World& author, SavedLevel& level, ObjectHandle root) noexcept {
            SpawnParams params;
            params.level = root;
            auto actor = author.SpawnActor<RpcActor>(params);
            REQUIRE(actor);
            CHECK(author.With<Actor>(
                actor.Value(), [](Actor& value) noexcept { return value.SetReplicated(true); }));
            level.extra = author.GetEntityId(actor.Value());
        },
        nullptr);
    rules = &games.server.state;
    World& world = *games.server.Current();
    const ObjectHandle level = saved.Open(world, types);
    REQUIRE(!level.IsNull());
    REQUIRE(!world.FindActorByEntityId(saved.extra).IsNull());
    rules = &games.client.state;
    REQUIRE(
        !saved.Open(*games.client.Current(), games.client.engine->Types(), {.serverContent = true})
             .IsNull());
    games.Run(30);
    const ObjectHandle speaker = world.FindActorByEntityId(saved.extra);
    REQUIRE(!games.Remote(speaker).IsNull());
    const LastWords words;
    rules = &games.server.state;
    REQUIRE(world.DestroyLevel(level));
    games.Run(30);
    CHECK((words.calls == 1 && CallDrops(games, NetRpcDrop::WithLevel) == 2));
    CHECK((CallDrops(games, NetRpcDrop::NotRegistered) == 0 && bodies.count == 0));
    CHECK((games.IsBalanced() && logs.warnings == 0 && logs.errors == 0));
}

} // namespace rocks::net::test::net_game_rpc_destroy_tests_file
