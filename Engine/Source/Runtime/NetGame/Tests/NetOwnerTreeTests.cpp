#include "NetWorldReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 소유 연결을 Owner 사슬에서 찾는 규칙의 시험이다(Docs/Design/GameNetworking 6.23절).
namespace rocks::net::test::net_owner_tree_tests_file {

namespace {

const TypeId& PlainType() noexcept {
    static const TypeId type = ObjectTypeIdOf<Actor>();
    return type;
}

} // namespace

TEST(NetOwnerTree_ConnectionsComeFromTheChain) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle first = server.Spawn(PlainType(), true);
    const ObjectHandle second = server.Spawn(PlainType(), false);
    const ObjectHandle pawn = server.Spawn(PlainType(), false, first);
    const ObjectHandle weapon = server.Spawn(PlainType(), true, pawn);
    const ObjectHandle bullet = server.Spawn(PlainType(), true, weapon);
    server.Frame();
    CHECK(server.Connection(weapon) == 0);
    server.replication->SyncPlayer(one, first, {});
    server.replication->SyncPlayer(two, second, {});
    // PlayerController 자신도 자기 연결의 것이다.
    CHECK(server.Connection(first) == one);
    CHECK(server.Connection(weapon) == one && server.Connection(bullet) == one);

    REQUIRE(server.SetOwner(pawn, second));
    CHECK(server.Connection(weapon) == two && server.Connection(bullet) == two);
    CHECK(server.Connection(first) == one);
    REQUIRE(server.SetOwner(weapon, ObjectHandle{}));
    CHECK(server.Connection(weapon) == 0 && server.Connection(bullet) == 0);
    REQUIRE(server.SetOwner(weapon, pawn));
    CHECK(server.Connection(bullet) == two);

    // 등록하지 않은 가운데 Actor가 없어진다.
    REQUIRE(server.world->DestroyActor(pawn));
    CHECK(server.Connection(bullet) == two);
    server.Frame();
    CHECK(server.Connection(weapon) == 0 && server.Connection(bullet) == 0);
    // PlayerController가 바뀌면 옛 것의 소유물은 떨어진다.
    REQUIRE(server.SetOwner(weapon, first));
    CHECK(server.Connection(bullet) == one);
    server.replication->SyncPlayer(one, second, {});
    CHECK(server.Connection(bullet) == 0 && server.Connection(first) == 0);
}

// 시작하지 않은 Actor는 소유자가 바뀌거나 없어져도 알리지 않는다.
TEST(NetOwnerTree_UnstartedOwnersAreReadAgain) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle first = server.Spawn(PlainType(), false);
    const ObjectHandle second = server.Spawn(PlainType(), false);
    const ObjectHandle middle = server.SpawnDeferred(PlainType(), false, first);
    const ObjectHandle actor = server.Spawn(PlainType(), true, middle);
    server.Frame();
    server.replication->SyncPlayer(one, first, {});
    server.replication->SyncPlayer(two, second, {});
    CHECK(server.Connection(actor) == one);
    CHECK(server.replication->Owners().UnsettledCount() == 1);
    REQUIRE(server.SetOwner(middle, second));
    server.replication->Prepare();
    CHECK(server.Connection(actor) == two);
    REQUIRE(server.SetOwner(middle, first));
    server.replication->Prepare();
    CHECK(server.Connection(actor) == one);
    // 시작하면 더 살피지 않는다.
    REQUIRE(server.world->FinishSpawning(middle));
    server.Frame();
    server.replication->Prepare();
    CHECK(server.replication->Owners().UnsettledCount() == 0);
    CHECK(server.Connection(actor) == one);

    const ObjectHandle lost = server.SpawnDeferred(PlainType(), false, first);
    REQUIRE(server.SetOwner(actor, lost));
    CHECK(server.Connection(actor) == one);
    REQUIRE(server.world->DestroyActor(lost));
    server.replication->Prepare();
    CHECK(server.Connection(actor) == 0);
    CHECK(server.replication->Owners().UnsettledCount() == 0);
    server.Frame();
    server.replication->Prepare();
    CHECK(server.Connection(actor) == 0);
}

// 시작하지 않고 없어진 소유자는 알림이 없어 다음 Prepare까지 남는다. 그사이 새 Actor가 같은 slot을
// 받아도 둘을 섞지 않는다.
TEST(NetOwnerTree_NewActorsTakeThePlaceOfLostOnes) {
    ServerWorld server;
    const NetOwnerTree& owners = server.replication->Owners();
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle lost = server.SpawnDeferred(PlainType(), false);
    const ObjectHandle first = server.Spawn(PlainType(), true, lost);
    const ObjectHandle second = server.Spawn(PlainType(), true, lost);
    server.Frame();
    server.replication->SyncPlayer(one, lost, {});
    server.Send();
    CHECK(server.Connection(first) == one && server.Connection(second) == one);
    CHECK(owners.Count() == 3 && owners.UnsettledCount() == 1);
    REQUIRE(server.world->DestroyActor(lost));
    // slot은 수집이 끝나야 돌아오고, 함께 없어진 component의 slot이 먼저 나올 수 있다.
    server.world->RequestFullCollection();
    for (uint32 frame = 0; frame < 100 && !server.world->IsFullCollectionSettled(); ++frame) {
        server.Frame();
    }

    REQUIRE(server.world->IsFullCollectionSettled());
    ObjectHandle fresh{};
    for (uint32 made = 0; made < 100 && fresh.slot != lost.slot; ++made) {
        fresh = server.SpawnDeferred(PlainType(), false);
    }

    REQUIRE((fresh.slot == lost.slot && fresh != lost));
    CHECK(owners.Count() == 3 && owners.UnsettledCount() == 1);
    // 새것을 찾는 동안 앞의 것이 자리를 내준다. 거기 딸려 있던 것은 바로 연결을 잃는다.
    REQUIRE(server.SetOwner(first, fresh));
    CHECK(server.Connection(first) == 0 && server.Connection(second) == 0);
    CHECK(owners.Count() == 4 && owners.UnsettledCount() == 2);
    server.replication->SyncPlayer(two, fresh, {});
    CHECK(server.Connection(first) == two && server.Connection(second) == 0);
    // 앞의 것을 치워도 새것의 자리는 그대로다.
    server.Send();
    CHECK(owners.Count() == 3 && owners.UnsettledCount() == 1);
    CHECK(server.Connection(first) == two && server.Connection(second) == 0);
    server.replication->RemoveConnection(one);
    REQUIRE(server.SetOwner(second, fresh));
    CHECK(server.Connection(second) == two);
    REQUIRE(server.world->FinishSpawning(fresh));
    server.Frame();
    server.Send();
    CHECK(owners.Count() == 3 && owners.UnsettledCount() == 0);
    server.replication->SyncPlayer(two, {}, {});
    CHECK(server.Connection(first) == 0 && server.Connection(second) == 0);
}

TEST(NetOwnerTree_CyclesHaveNoConnection) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const ObjectHandle controller = server.Spawn(PlainType(), false);
    const ObjectHandle a = server.Spawn(PlainType(), true, controller);
    const ObjectHandle b = server.Spawn(PlainType(), true, a);
    server.Frame();
    server.replication->SyncPlayer(one, controller, {});
    REQUIRE(server.Connection(b) == one);
    REQUIRE(server.WriteOwner(a, b));
    CHECK(server.Connection(a) == 0 && server.Connection(b) == 0);
    server.replication->Prepare();
    CHECK(server.Connection(a) == 0 && server.Connection(b) == 0);
    // 자기가 자기의 소유자여도 끝난다.
    REQUIRE(server.WriteOwner(b, b));
    server.replication->Prepare();
    CHECK(server.Connection(a) == 0 && server.Connection(b) == 0);
    REQUIRE(server.WriteOwner(b, controller));
    server.replication->Prepare();
    CHECK(server.Connection(a) == one && server.Connection(b) == one);
    CHECK(server.replication->Owners().UnsettledCount() == 0);
}

TEST(NetOwnerTree_LongChainsHaveNoConnection) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    const uint32 one = server.Connect();
    const ObjectHandle controller = server.Spawn(PlainType(), false);
    ObjectHandle chain[NetOwnerTree::MaxChain + 2];
    ObjectHandle owner = controller;
    for (ObjectHandle& actor : chain) {
        actor = server.Spawn(PlainType(), true, owner);
        owner = actor;
    }

    server.Frame();
    server.replication->SyncPlayer(one, controller, {});
    CHECK(server.Connection(chain[NetOwnerTree::MaxChain - 1]) == one);
    CHECK(server.Connection(chain[NetOwnerTree::MaxChain]) == 0);
    CHECK(server.Connection(chain[NetOwnerTree::MaxChain + 1]) == 0);
    CHECK(logs.errors == 1);
    // 짧아지면 찾는다.
    REQUIRE(server.SetOwner(chain[2], controller));
    CHECK(server.Connection(chain[NetOwnerTree::MaxChain + 1]) == one);
}

TEST(NetOwnerTree_ConnectionNumbersAreNotInherited) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const ObjectHandle controller = server.Spawn(PlainType(), true);
    const ObjectHandle pawn = server.Spawn(PlainType(), true, controller);
    server.Frame();
    server.replication->SyncPlayer(one, controller, pawn);
    CHECK(server.Connection(pawn) == one);
    CHECK(server.Server().ControllerOf(server.Find(pawn)) == one);
    server.replication->RemoveConnection(one);
    CHECK(server.Connection(pawn) == 0 && server.Server().ControllerOf(server.Find(pawn)) == 0);
    // 새 접속이 같은 번호를 받아도 앞사람의 것은 앞사람의 것으로 남지 않는다.
    REQUIRE(server.Connect() == one);
    server.Send();
    CHECK(server.Connection(pawn) == 0 && server.Connection(controller) == 0);
    REQUIRE(server.SetOwner(pawn, ObjectHandle{}));
    REQUIRE(server.SetOwner(pawn, controller));
    CHECK(server.Connection(pawn) == 0);
}

// 함께 예측하는 Actor도 그 연결이 조종한다. 묶음을 떠나면 놓고, 남은 것은 건드리지 않는다.
TEST(NetOwnerTree_ThePredictedActorsAreControlledToo) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle controller = server.Spawn(PlainType(), false);
    const ObjectHandle pawn = server.Spawn(PlainType(), true, controller);
    const ObjectHandle weapon = server.Spawn(PlainType(), true, controller);
    server.Frame();
    NetWorldReplication& replication = *server.replication;
    const auto controls = [&](uint32 forPawn, uint32 forWeapon) noexcept {
        return server.Server().ControllerOf(server.Find(pawn)) == forPawn &&
               server.Server().ControllerOf(server.Find(weapon)) == forWeapon;
    };
    const ObjectHandle both[] = {pawn, weapon};
    replication.SyncPlayer(one, controller, pawn, Span<const ObjectHandle>(both));
    CHECK(controls(one, one));
    replication.SyncPlayer(one, controller, {}, Span<const ObjectHandle>(&weapon, 1));
    CHECK(controls(0, one));
    // 그사이 다른 연결이 가져간 것은 놓지 않는다.
    replication.SyncPlayer(two, {}, {}, Span<const ObjectHandle>(&weapon, 1));
    CHECK(controls(0, two));
    replication.SyncPlayer(one, controller, pawn);
    CHECK(controls(one, two));
}

TEST(NetOwnerTree_PawnsPassBetweenPlayers) {
    ServerWorld server;
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle first = server.Spawn(PlainType(), false);
    const ObjectHandle second = server.Spawn(PlainType(), false);
    const ObjectHandle a = server.Spawn(PlainType(), true, first);
    const ObjectHandle b = server.Spawn(PlainType(), true, second);
    server.Frame();
    NetWorldReplication& replication = *server.replication;
    const auto controls = [&](uint32 forA, uint32 forB) noexcept {
        return server.Server().ControllerOf(server.Find(a)) == forA &&
               server.Server().ControllerOf(server.Find(b)) == forB;
    };
    replication.SyncPlayer(one, first, a);
    replication.SyncPlayer(two, second, b);
    CHECK(controls(one, two));
    // 한 frame에 맞바꾼다. 누구부터 맞추든 같다.
    replication.SyncPlayer(one, first, b);
    replication.SyncPlayer(two, second, a);
    CHECK(controls(two, one));
    replication.SyncPlayer(two, second, b);
    replication.SyncPlayer(one, first, a);
    CHECK(controls(one, two));
    // 조종하던 것이 다시 등록되면 다시 정한다.
    REQUIRE(server.SetReplicated(a, false));
    REQUIRE(server.SetReplicated(a, true));
    CHECK(controls(0, two));
    replication.SyncPlayer(one, first, a);
    CHECK(controls(one, two));
    replication.SyncPlayer(one, first, {});
    CHECK(controls(0, two));
    // PlayerController를 한 번에 맞바꿔도 같다.
    replication.SyncPlayer(one, second, {});
    replication.SyncPlayer(two, first, {});
    CHECK(server.Connection(a) == two && server.Connection(b) == one);
    replication.SyncPlayer(two, second, b);
    replication.SyncPlayer(one, first, {});
    CHECK(server.Connection(a) == one && server.Connection(b) == two);
    // PlayerController가 정리되면 소유가 끝난다.
    REQUIRE(server.world->DestroyActor(second));
    server.Frame();
    CHECK(server.Connection(b) == 0);
    const usize count = replication.Owners().Count();
    replication.SyncPlayer(two, second, b);
    replication.SyncPlayer(one, second, {});
    // 없는 것을 새로 적지 않는다. first는 a의 소유자라 남는다.
    CHECK(server.Connection(b) == 0 && replication.Owners().Count() == count);
}

// 소유자를 적을 메모리가 어디에서 없어도 다음 송신이 사슬을 끝까지 찾는다.
TEST(NetOwnerTree_FailedOwnersAreRetried) {
    constexpr usize Length = 40;
    bool reached = true;
    uint32 failures = 0;
    for (uint64 attempt = 1; reached; ++attempt) {
        ServerWorld server;
        const uint32 one = server.Connect();
        const ObjectHandle controller = server.Spawn(PlainType(), false);
        ObjectHandle actor = controller;
        for (usize index = 0; index < Length; ++index) {
            actor = server.Spawn(PlainType(), index + 1 == Length, actor);
        }

        server.replication->SyncPlayer(one, controller, {});
        server.Send();
        server.failing.FailOnAttempt(attempt);
        server.Frame();
        reached = server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        server.Send();
        CHECK(server.Connection(actor) == one);
        CHECK(server.replication->Owners().Count() == Length + 1);
        CHECK(server.replication->Owners().UnsettledCount() == 0);
        failures += reached;
    }

    CHECK(failures > 5);
}

// 아무 순서로 바꾸고 할당을 실패시켜도, 한 번 온전히 보내고 나면 World의 상태에서 바로 계산한 것과
// 같다.
TEST(NetOwnerTree_RandomChangesMatchTheWorld) {
    constexpr uint32 Rounds = 6;
    constexpr uint32 Steps = 160;
    constexpr usize Actors = 14;
    constexpr usize Players = 3;
    for (uint32 round = 0; round < Rounds; ++round) {
        RandomStream random(0x4e5750 + round);
        ServerWorld server;
        World& world = *server.world;
        NetWorldReplication& replication = *server.replication;
        ObjectHandle actors[Actors];
        uint32 connections[Players] = {};
        // actors의 자리 + 1이다. 0이면 PlayerController가 없다.
        usize controllers[Players] = {};
        const auto pick = [&]() noexcept { return random.NextUInt32Below(Actors); };
        const auto sync = [&]() noexcept {
            for (usize player = 0; player < Players; ++player) {
                if (connections[player] != 0) {
                    replication.SyncPlayer(
                        connections[player],
                        controllers[player] != 0 ? actors[controllers[player] - 1] : ObjectHandle{},
                        {});
                }
            }
        };
        // 시작하지 않고 파괴를 기다리는 것은 없어진 것이다.
        const auto exists = [&](ObjectHandle actor) noexcept {
            return world.HasActor(actor) &&
                   (!world.IsPendingDestroy(actor) || world.IsActorStartAnnounced(actor));
        };
        for (uint32 step = 0; step < Steps; ++step) {
            const bool fails = random.NextUInt32Below(4) == 0;
            if (fails) {
                server.failing.FailFromAttempt(1 + random.NextUInt32Below(4));
            }

            for (uint32 change = 1 + random.NextUInt32Below(4); change > 0; --change) {
                if (random.NextUInt32Below(4) == 0) {
                    server.Frame(); // 없앤 것의 slot을 다음 것이 받는다
                }

                const usize at = pick();
                const bool alive =
                    world.HasActor(actors[at]) && !world.IsPendingDestroy(actors[at]);
                switch (random.NextUInt32Below(8)) {
                case 0:
                case 1:
                    if (!alive) {
                        const bool deferred = random.NextUInt32Below(3) == 0;
                        actors[at] = server.SpawnDeferred(PlainType(), random.NextUInt32Below(4));
                        if (!deferred) {
                            CHECK(world.FinishSpawning(actors[at]));
                        }
                    }

                    break;
                case 2:
                    if (alive) {
                        CHECK(world.DestroyActor(actors[at]));
                    }

                    break;
                case 3:
                    if (alive) {
                        CHECK(server.SetReplicated(actors[at], random.NextUInt32Below(2) == 0));
                    }

                    break;
                case 4: {
                    // 접속하거나 나간다.
                    const usize player = random.NextUInt32Below(Players);
                    if (connections[player] == 0) {
                        auto made = replication.AddConnection(1);
                        connections[player] = made ? made.Value() : 0;
                    } else {
                        replication.RemoveConnection(connections[player]);
                        connections[player] = 0;
                    }

                    break;
                }
                case 5: {
                    // 다른 사람의 것이 아닌 Actor를 PlayerController로 삼는다.
                    const usize player = random.NextUInt32Below(Players);
                    bool taken = false;
                    for (const usize other : controllers) {
                        taken = taken || other == at + 1;
                    }

                    controllers[player] = taken ? 0 : at + 1;
                    break;
                }
                default: {
                    const ObjectHandle owner = actors[pick()];
                    if (alive && world.HasActor(owner)) {
                        // 가끔 고리가 된다.
                        CHECK(server.WriteOwner(actors[at], owner));
                    } else if (alive) {
                        CHECK(server.WriteOwner(actors[at], ObjectHandle{}));
                    }

                    break;
                }
                }
            }

            if (random.NextUInt32Below(2) == 0) {
                server.Frame();
            }

            // 일부만 되어도 남의 연결로 가지는 않는다. 그것은 아래와 같은 계산으로 확인한다.
            if (random.NextUInt32Below(3) == 0) {
                sync();
                server.Send();
            }

            server.failing.DisableFailure();
            sync();
            server.Send();
            // 등록한 것과 연결을 가진 것, 그 소유자들만 남는다.
            ObjectHandle needed[Actors];
            usize neededCount = 0;
            bool anyCycle = false;
            for (usize at = 0; at < Actors; ++at) {
                bool holds = server.Has(actors[at]);
                for (usize player = 0; player < Players; ++player) {
                    holds = holds || (connections[player] != 0 && controllers[player] == at + 1 &&
                                      exists(actors[at]));
                }

                ObjectHandle current = holds ? actors[at] : ObjectHandle{};
                for (usize depth = 0; exists(current); ++depth) {
                    if (depth > Actors) {
                        anyCycle = true;
                        break;
                    }

                    bool listed = false;
                    for (usize index = 0; index < neededCount; ++index) {
                        listed = listed || needed[index] == current;
                    }

                    if (!listed) {
                        needed[neededCount++] = current;
                    }

                    current = server.OwnerOf(current);
                }
            }

            CHECK(replication.Owners().Count() <= neededCount);
            CHECK(anyCycle || replication.Owners().Count() == neededCount);
            for (const ObjectHandle actor : actors) {
                const bool started = world.IsActorStartAnnounced(actor);
                const bool wanted = started && world.WantsActorReplication(actor);
                // 파괴를 기다리는 것은 있던 등록만 남는다.
                CHECK(!server.Has(actor) || wanted);
                CHECK(server.Has(actor) == wanted || world.IsPendingDestroy(actor));
                if (!server.Has(actor)) {
                    continue;
                }

                uint32 expected = 0;
                ObjectHandle current = actor;
                for (usize depth = 0; depth <= Actors && expected == 0; ++depth) {
                    for (usize player = 0; player < Players; ++player) {
                        if (controllers[player] != 0 && connections[player] != 0 &&
                            actors[controllers[player] - 1] == current && !current.IsNull()) {
                            expected = connections[player];
                        }
                    }

                    current = server.OwnerOf(current);
                    if (!exists(current)) {
                        break;
                    }
                }

                // 고리 안에서는 어디서 끊었는지에 따라 연결을 못 찾을 수 있다.
                bool cyclic = false;
                ObjectHandle walker = actor;
                for (usize depth = 0; depth <= Actors; ++depth) {
                    walker = server.OwnerOf(walker);
                    cyclic = depth == Actors && world.HasActor(walker);
                }

                CHECK(server.Connection(actor) == expected ||
                      (cyclic && server.Connection(actor) == 0));
            }
        }
    }
}

} // namespace rocks::net::test::net_owner_tree_tests_file
