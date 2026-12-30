#include "NetGameRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcOutbox.h>

// 객체가 등록되기 전에 부른 RPC를 두 엔진으로 본다(Docs/Design/GameNetworking 8.11절의 "쥐기").
// 규칙 하나하나는 NetReplication의 NetRpcHoldTests가 본다.
namespace rocks::net::test::net_game_rpc_hold_tests_file {

using namespace net_game_rpc;
using world_fixture::RpcMoment;

namespace {

constexpr StringView NotReplicatedText = "the object is not replicated now";

// 서버의 객체가 깨어나고, 켜지고, 시작하는 자리에서 부른다. 클라이언트의 것은 보지 않는다.
struct MomentCalls {
    MomentCalls() noexcept {
        world_fixture::SetRpcMomentHook(&MomentCalls::Hook, this);
    }

    ~MomentCalls() {
        world_fixture::SetRpcMomentHook(nullptr, nullptr);
    }

    MomentCalls(const MomentCalls&) = delete;
    MomentCalls& operator=(const MomentCalls&) = delete;

    static void Hook(RpcActor* actor, RpcComponent* component, RpcMoment moment,
                     void* user) noexcept {
        MomentCalls& self = *static_cast<MomentCalls*>(user);
        if (actor != nullptr) {
            if (self.actors && actor->GetWorld().HasAuthority()) {
                ++self.calls;
                actor->SendShout(static_cast<int32>(moment));
            }
        } else if (component->GetWorld().HasAuthority()) {
            // 처음 부르기 앞에 복제를 켠다.
            CHECK(component->SetReplicated(true));
            ++self.calls;
            component->SendRing();
        }
    }

    bool actors = true;
    uint32 calls = 0;
};

uint64 CallDrops(Games& games, NetRpcDrop why) noexcept {
    return Games::Drops(games.ServerStats(), NetRpcStage::Call, why);
}

usize Held(Games& games) noexcept {
    return games.server.Host().ServerReplication()->Rpcs().HeldCalls();
}

} // namespace

// Spawn 안과 바로 뒤에 부른 것이 부른 순서로 돈다.
TEST(NetGameRpcHold_CallsFromTheFirstMomentsArrive) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    bodies.values = &values;
    Games games;
    games.Join();
    ObjectHandle actor;
    {
        const MomentCalls moments;
        rules = &games.server.state;
        actor = SpawnReplicated<RpcActor>(games.server, {});
        CHECK((moments.calls == 2 && Held(games) == 2));
        games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(10); });
        CHECK((Held(games) == 3 && games.IsBalanced()));
        games.Run(5);
        CHECK(moments.calls == 3);
    }

    REQUIRE(values.Size() == 4);
    CHECK(values[0] == static_cast<int32>(RpcMoment::Awake));
    CHECK(values[1] == static_cast<int32>(RpcMoment::Enable));
    CHECK((values[2] == 10 && values[3] == static_cast<int32>(RpcMoment::Start)));
    CHECK((Held(games) == 0 && games.IsBalanced()));
    CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
}

// 방금 만든 Actor를 인자로 넘긴다.
TEST(NetGameRpcHold_ArgumentsMayBeNew) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle old = games.SpawnFor({});
    rules = &games.server.state;
    const ObjectHandle fresh = SpawnReplicated<RpcActor>(games.server, {});
    games.Tell(old,
               [&](RpcActor& value) noexcept { value.SendPoint(WeakObjectRef<Object>(fresh)); });
    games.Tell(fresh,
               [&](RpcActor& value) noexcept { value.SendPoint(WeakObjectRef<Object>(old)); });
    CHECK(Held(games) == 2);
    games.Run(5);
    const auto pointed = [&](ObjectHandle actor) noexcept {
        ObjectHandle found;
        CHECK(games.LookHere(actor, [&](RpcActor& value) noexcept {
            found = value.pointed;
            return value.points;
        }) == 1);
        return found;
    };
    CHECK((!games.Remote(fresh).IsNull() && pointed(old) == games.Remote(fresh)));
    CHECK(pointed(fresh) == games.Remote(old));
    CHECK((games.IsBalanced() && logs.warnings == 0 && logs.errors == 0));
}

// 있던 Actor에 더한 component가 처음 순간에 부른다. 루트의 뒤 것은 그 뒤에 선다.
TEST(NetGameRpcHold_NewComponentsCall) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    MomentCalls moments;
    moments.actors = false;
    // 본문이 돈 Actor의 차례다.
    struct Order {
        ObjectHandle actor;
        uint32 calls = 0;
        uint32 actorAt = 0;
    } order{.actor = games.Remote(actor)};
    bodies.user = &order;
    bodies.react = [](Object& object, void* user) noexcept {
        auto& seen = *static_cast<Order*>(user);
        ++seen.calls;
        seen.actorAt = object.Handle() == seen.actor ? seen.calls : seen.actorAt;
    };
    rules = &games.server.state;
    auto part = games.server.Current()->AddComponent<RpcComponent>(actor);
    REQUIRE(part);
    CHECK((moments.calls >= 2 && Held(games) == moments.calls));
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(1); });
    games.Run(5);
    const NetObjectReference reference =
        games.server.Host().ServerReplication()->FindReference(part.Value());
    const ObjectHandle here = games.client.Host().ClientReplication()->Find(reference);
    REQUIRE(!here.IsNull());
    CHECK(games.client.Current()->With<RpcComponent>(
        here, [&](RpcComponent& value) noexcept { CHECK(value.rings == moments.calls); }));
    CHECK((moments.calls == 3 && bodies.count == 4 && Held(games) == 0));
    // component가 Awake와 Enable에서 부른 것 뒤, Start에서 부른 것 앞이다.
    CHECK((order.calls == 4 && order.actorAt == 3));
    CHECK((games.IsBalanced() && logs.warnings == 0 && logs.errors == 0));
}

// 등록되기 전에 없앤 것과 복제하지 않는 것이다. 버리고, 까닭을 한 번 알린다.
TEST(NetGameRpcHold_ActorsThatNeverRegisterLoseTheirCalls) {
    for (const bool destroyed : {true, false}) {
        GameLogCounter logs(NetAllocator());
        logs.expectedText = NotReplicatedText;
        BodyLog bodies;
        Games games;
        games.Join();
        rules = &games.server.state;
        World& world = *games.server.Current();
        ObjectHandle actor;
        if (destroyed) {
            actor = SpawnReplicated<RpcActor>(games.server, {});
        } else {
            auto plain = world.SpawnActor<RpcActor>();
            REQUIRE(plain);
            actor = plain.Value();
        }

        games.Tell(actor, [](RpcActor& value) noexcept {
            value.SendShout(1);
            value.SendFlash();
        });
        CHECK((Held(games) == 2 && CallDrops(games, NetRpcDrop::NotRegistered) == 0));
        if (destroyed) {
            CHECK(world.DestroyActor(actor));
        }

        games.Run(5);
        CHECK((Held(games) == 0 && CallDrops(games, NetRpcDrop::NotRegistered) == 2));
        CHECK((bodies.count == 0 && games.IsBalanced()));
        // 이름이 다른 RPC 둘이다.
        CHECK((logs.expected == 2 && logs.warnings == 0 && logs.errors == 0));
    }
}

// World가 시작할 때부터 끝날 때까지 등록되지 못한 채 남은 것이다.
TEST(NetGameRpcHold_TheEndOfTheWorldDropsThem) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    {
        Games games;
        games.Join();
        rules = &games.server.state;
        const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
        games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(1); });
        CHECK(Held(games) == 1);
    }

    CHECK((bodies.count == 0 && logs.warnings == 0 && logs.errors == 0));
    CHECK((logs.replicationErrors == 0 && logs.replicationWarnings == 0));
}

// 다른 World로 옮긴다. 끝나는 Actor가 첫 패스 전에 부른 것까지 하나의 까닭으로 센다.
TEST(NetGameRpcHold_TravelCountsThem) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    rules = &games.server.state;
    const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
    games.Tell(actor, [](RpcActor& value) noexcept {
        value.SendShout(1);
        value.SendShout(2);
    });
    CHECK(Held(games) == 2);
    CHECK(games.server.Open("Harbor"));
    games.StepServer();
    CHECK((CallDrops(games, NetRpcDrop::WorldEnded) == 2 && Held(games) == 0));
    games.Run(Second);
    CHECK((bodies.count == 0 && logs.warnings == 0 && logs.errors == 0));
    CHECK((logs.replicationErrors == 0 && logs.replicationWarnings == 0));
}

// 받을 사람은 보낼 수 있게 된 때에 정한다. 그 전에 접속자가 없으면 듣는 사람이 없는 것이다.
TEST(NetGameRpcHold_NobodyListens) {
    GameLogCounter logs(NetAllocator());
    Games games;
    games.Run(5);
    rules = &games.server.state;
    const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
    games.Tell(actor, [](RpcActor& value) noexcept {
        value.SendShout(1);
        value.SendTell(2);
    });
    CHECK(Held(games) == 2);
    games.Run(5);
    CHECK((CallDrops(games, NetRpcDrop::NoRecipient) == 1 &&
           CallDrops(games, NetRpcDrop::NoOwner) == 1 && Held(games) == 0));
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

} // namespace rocks::net::test::net_game_rpc_hold_tests_file
