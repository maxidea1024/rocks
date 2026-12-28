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

// 레벨이 내려갈 때 아직 등록하지 않은 Actor다. 레벨을 다 올리기 전이거나, 방금 그 레벨에 만들었다.
TEST(NetGameRpcDestroy_LevelsTakeHeldCallsWithThem) {
    for (const bool placed : {true, false}) {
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
                CHECK(author.With<Actor>(actor.Value(), [](Actor& value) noexcept {
                    return value.SetReplicated(true);
                }));
                level.extra = author.GetEntityId(actor.Value());
            },
            nullptr);
        rules = &games.server.state;
        World& world = *games.server.Current();
        const ObjectHandle level = placed ? saved.Adopt(world, types) : saved.Open(world, types);
        REQUIRE(!level.IsNull());
        ObjectHandle actor = world.FindActorByEntityId(saved.extra);
        if (!placed) {
            games.Run(3);
            rules = &games.server.state;
            SpawnParams params;
            params.level = level;
            auto made = world.SpawnActor<RpcActor>(params);
            REQUIRE(made);
            actor = made.Value();
            CHECK(world.With<Actor>(
                actor, [](Actor& value) noexcept { return value.SetReplicated(true); }));
        }

        const NetRpcOutbox& rpcs = games.server.Host().ServerReplication()->Rpcs();
        games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(1); });
        REQUIRE(rpcs.HeldCalls() == 1);
        REQUIRE(world.DestroyLevel(level));
        games.Run(5);
        CHECK((rpcs.HeldCalls() == 0 && CallDrops(games, NetRpcDrop::WithLevel) == 1));
        CHECK((CallDrops(games, NetRpcDrop::NotRegistered) == 0 && bodies.count == 0));
        CHECK((games.IsBalanced() && logs.warnings == 0 && logs.errors == 0));
    }
}

// 없어지는 Actor는 마지막 말을 보낼 때까지 자기 그룹을 쓴다.
TEST(NetGameRpcDestroy_GroupsLastUntilTheLastCalls) {
    BodyLog bodies;
    Games games;
    games.Join();
    NetHost& host = games.server.Host();
    auto red = host.ServerReplication()->AddGroup("Red");
    REQUIRE(red);
    REQUIRE(host.ServerReplication()->SetGroupMember(red.Value(), LinkAt(games.server, 0), true));
    const ObjectHandle actor = games.SpawnFor({});
    REQUIRE(host.SetActorGroup(actor, red.Value()));
    games.Run(5);
    struct Last {
        NetHost& host;
        NetGroupId group;
        ErrorCode error = ErrorCode::None;
        uint32 calls = 0;
    } last{.host = host, .group = red.Value()};
    world_fixture::SetRpcMomentHook(
        [](RpcActor* self, RpcComponent*, RpcMoment moment, void* user) noexcept {
            auto& state = *static_cast<Last*>(user);
            if (self != nullptr && moment == RpcMoment::Destroy &&
                self->GetWorld().HasAuthority()) {
                ++state.calls;
                self->SendShout(1);
                auto removed = state.host.RemoveGroup(state.group);
                state.error = removed ? ErrorCode::None : removed.Error();
            }
        },
        &last);
    rules = &games.server.state;
    CHECK(games.server.Current()->DestroyActor(actor));
    games.Run(10);
    world_fixture::SetRpcMomentHook(nullptr, nullptr);
    CHECK((last.calls == 1 && last.error == ErrorCode::Busy && bodies.count == 1));
    CHECK((host.RemoveGroup(red.Value()) && games.IsBalanced()));
}

// OnDestroy 안에서 소유자를 바꿔도 마지막 말은 끝나기 전의 소유자에게 간다.
TEST(NetGameRpcDestroy_TheLastOwnerHearsTheEnd) {
    for (const bool owned : {true, false}) {
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        Games games;
        games.Join();
        const ObjectHandle player = ControllerAt(games.server, 0);
        const ObjectHandle actor = games.SpawnFor(owned ? player : ObjectHandle{});
        struct Change {
            ObjectHandle owner;
            uint32 calls = 0;
        } change{.owner = owned ? ObjectHandle{} : player};
        world_fixture::SetRpcMomentHook(
            [](RpcActor* self, RpcComponent*, RpcMoment moment, void* user) noexcept {
                auto& now = *static_cast<Change*>(user);
                if (self != nullptr && moment == RpcMoment::Destroy &&
                    self->GetWorld().HasAuthority()) {
                    ++now.calls;
                    (void)self->SetOwner(now.owner);
                    self->SendTell(7);
                }
            },
            &change);
        rules = &games.server.state;
        CHECK(games.server.Current()->DestroyActor(actor));
        games.Run(10);
        world_fixture::SetRpcMomentHook(nullptr, nullptr);
        CHECK((change.calls == 1 && bodies.count == (owned ? 1u : 0u)));
        CHECK(CallDrops(games, NetRpcDrop::NoOwner) == (owned ? 0u : 1u));
        CHECK((games.IsBalanced() && logs.warnings == 0 && logs.errors == 0));
    }
}

// OnDestroy 안에서 다른 Actor를 없애거나, 자기의 복제를 끄고 켜거나, 자기 레벨을 내린다. 무엇을
// 해도 부른 것이 빠짐없이 끝나고 클라이언트에 남는 객체가 없다.
TEST(NetGameRpcDestroy_EndingActorsMayChangeOthers) {
    enum class Act : uint32 {
        DestroyOther,
        StopSelf,
        RestartSelf,
        DestroyLevel,
        ChangeOwner,
        AddComponent,
        RemoveComponent,
        Count
    };
    for (uint32 act = 0; act < static_cast<uint32>(Act::Count); ++act) {
        for (const bool pending : {true, false}) {
            GameLogCounter logs(NetAllocator());
            BodyLog bodies;
            Games games;
            games.Join();
            rules = &games.server.state;
            World& world = *games.server.Current();
            ObjectHandle level;
            if (static_cast<Act>(act) == Act::DestroyLevel) {
                auto made = world.CreateLevel("Annex");
                REQUIRE(made);
                level = made.Value();
            }

            const auto spawn = [&]() noexcept -> ObjectHandle {
                rules = &games.server.state;
                SpawnParams params;
                params.level = level;
                auto actor = world.SpawnActor<RpcActor>(params);
                CHECK(actor);
                if (!actor) {
                    return {};
                }

                CHECK(world.With<Actor>(actor.Value(), [](Actor& value) noexcept {
                    return value.SetReplicated(true);
                }));
                return actor.Value();
            };
            const ObjectHandle actor = spawn();
            const ObjectHandle other = spawn();
            auto button = world.AddComponent<RpcComponent>(actor);
            REQUIRE(button);
            CHECK(world.With<Component>(button.Value(), [](Component& value) noexcept {
                return value.SetReplicated(true);
            }));
            REQUIRE(games.RunUntil([&]() noexcept {
                return !games.Remote(actor).IsNull() && !games.Remote(other).IsNull();
            }));
            games.Run(5);
            const ObjectHandle here = games.Remote(actor);
            const ObjectHandle otherHere = games.Remote(other);

            struct State {
                Act act;
                ObjectHandle actor;
                ObjectHandle other;
                ObjectHandle level;
                ObjectHandle button;
                uint32 calls = 0;
            } state{.act = static_cast<Act>(act),
                    .actor = actor,
                    .other = other,
                    .level = level,
                    .button = button.Value()};
            world_fixture::SetRpcMomentHook(
                [](RpcActor* self, RpcComponent*, RpcMoment moment, void* user) noexcept {
                    auto& now = *static_cast<State*>(user);
                    if (self == nullptr || moment != RpcMoment::Destroy ||
                        !self->GetWorld().HasAuthority()) {
                        return;
                    }

                    World& there = self->GetWorld();
                    ++now.calls;
                    self->SendShout(1);
                    if (self->Handle() == now.actor) {
                        switch (now.act) {
                        case Act::DestroyOther:
                            CHECK(there.DestroyActor(now.other));
                            break;
                        case Act::StopSelf:
                            (void)self->SetReplicated(false);
                            break;
                        case Act::RestartSelf:
                            (void)self->SetReplicated(false);
                            (void)self->SetReplicated(true);
                            break;
                        case Act::DestroyLevel:
                            (void)there.DestroyLevel(now.level);
                            break;
                        case Act::ChangeOwner:
                            (void)self->SetOwner(now.other);
                            break;
                        case Act::AddComponent:
                            // 끝나는 Actor에는 더할 수 없다. 더해졌다면 그 호출도 빠짐없이 끝난다.
                            if (auto late = there.AddComponent<RpcComponent>(now.actor)) {
                                (void)there.With<RpcComponent>(late.Value(),
                                                               [](RpcComponent& value) noexcept {
                                                                   (void)value.SetReplicated(true);
                                                                   value.SendRing();
                                                               });
                            }

                            break;
                        case Act::RemoveComponent:
                            CHECK(there.With<RpcComponent>(
                                now.button,
                                [](RpcComponent& value) noexcept { value.SendRing(); }));
                            (void)there.DestroyComponent(now.button);
                            break;
                        case Act::Count:
                            break;
                        }
                    }

                    self->SendShout(2);
                },
                &state);
            if (pending) {
                for (const ObjectHandle one : {actor, other}) {
                    games.Tell(one, [](RpcActor& value) noexcept { value.SendShout(0); });
                }
            }

            rules = &games.server.state;
            CHECK(world.DestroyActor(actor));
            games.Run(20);
            const NetRpcOutbox& rpcs = games.server.Host().ServerReplication()->Rpcs();
            CHECK((games.IsBalanced() && rpcs.PendingCalls(LinkAt(games.server, 0)) == 0 &&
                   rpcs.HeldCalls() == 0));
            CHECK(!games.client.Current()->HasActor(here));
            CHECK(games.server.Host().ServerReplication()->Find(actor).IsNull());
            const bool both = state.act == Act::DestroyOther || !world.HasActor(other);
            CHECK(state.calls == (both ? 2 : 1));
            CHECK(games.client.Current()->HasActor(otherHere) == !both);
            if (state.act == Act::DestroyOther) {
                CHECK(bodies.count == (pending ? 6 : 4));
            }

            // 남은 것은 여전히 듣는다.
            if (!both) {
                const uint32 before = bodies.count;
                games.Tell(other, [](RpcActor& value) noexcept { value.SendShout(5); });
                games.Run(5);
                CHECK(bodies.count == before + 1);
            }

            world_fixture::SetRpcMomentHook(nullptr, nullptr);
            CHECK((logs.errors == 0 && logs.replicationErrors == 0));
            CHECK(games.client.Host().State() == NetHostState::Started);
        }
    }
}

} // namespace rocks::net::test::net_game_rpc_destroy_tests_file
