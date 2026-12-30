#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// prefab 여럿을 아무렇게나 만들고 없애고 붙이고 떼고 켜고 끄며 패킷과 에셋을 늦춘다. 멈추면 두
// World의 것이 같아야 한다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_random_tests_file {

using world_fixture::PlacedActor;

namespace {

constexpr usize MaxInFlight = 3;
constexpr usize MaxActors = 12;
constexpr Guid Convoys[] = {{0x4e505245'46414204ull, 1}, {0x4e505245'46414204ull, 2}};
constexpr Guid Loner{0x4e505245'46414204ull, 3};

struct RandomPrefabs {
    explicit RandomPrefabs(uint32 seed) noexcept
        : random(seed), actors(link.server.allocator), kept(link.server.allocator) {
        for (const Guid& prefab : Convoys) {
            PublishConvoy(link, true, prefab);
        }

        const ObjectHandle root = link.Author<PlacedActor>();
        (void)AddArm(link.Source(), root, RootOf(link.Source(), root), Vec3d(0.0, 5.0, 0.0));
        (void)AddMount(link.Source(), root, RootOf(link.Source(), root), Vec3d(5.0, 0.0, 0.0));
        link.Publish(Loner, Span<const ObjectHandle>(&root, 1));
    }

    uint32 Pick(usize count) noexcept {
        return random.NextUInt32Below(static_cast<uint32>(count));
    }

    Vec3d Place() noexcept {
        return Vec3d(Pick(4'000), Pick(4'000), Pick(4'000));
    }

    void Spawn() noexcept {
        SpawnPrefabParams params;
        params.transform.translation = Place();
        params.tracked = Pick(3) == 0;
        const uint32 kind = Pick(3);
        auto spawned = link.TrySpawn(kind == 2 ? Loner : Convoys[kind], params);
        REQUIRE(spawned);
        REQUIRE(actors.TryAppend(spawned.Value().actors.View()));
        made += static_cast<uint32>(spawned.Value().actors.Size());
    }

    void Change() noexcept {
        World& world = link.Server();
        if (actors.IsEmpty() || (actors.Size() < MaxActors && Pick(6) == 0)) {
            Spawn();
            return;
        }

        if (Pick(8) == 0) {
            const Guid prefabs[] = {Convoys[0], Convoys[1], Loner};
            link.clientShelf.Answer(prefabs[Pick(3)],
                                    Pick(2) == 0 ? ErrorCode::NotReady : ErrorCode::None);
            return;
        }

        const usize index = Pick(actors.Size());
        const ObjectHandle actor = actors[index];
        const uint32 kind = Pick(16);
        if (kind < 5) {
            MoveActor(world, actor, Place());
        } else if (kind < 7) {
            // 자기 아래에 붙이는 것은 거절된다.
            const ObjectHandle target = ArmOf(world, actors[Pick(actors.Size())]);
            (void)world.With<SceneComponent>(
                RootOf(world, actor), [target](SceneComponent& root) noexcept {
                    return root.AttachTo(target, AttachmentRules::KeepRelativeTransform());
                });
        } else if (kind == 7) {
            DetachActor(world, actor);
        } else if (kind < 10) {
            REQUIRE(link.server.SetReplicated(actor, Pick(2) == 0));
        } else if (kind < 12) {
            REQUIRE(link.server.Configure(
                actor, Pick(2) == 0 ? NetFilterKind::OwnerOnly : NetFilterKind::Always, false));
        } else if (kind == 12) {
            (void)AddArm(world, actor, RootOf(world, actor), Vec3d(1.0, 2.0, 3.0));
        } else if (kind == 13) {
            // 떼어 낸 뒤 다시 켜면 클라이언트에는 따로 있는 것 둘이 된다.
            const ObjectHandle mine = link.Remote(actor);
            REQUIRE(link.server.Stop(actor, true));
            if (link.client.IsLive(mine)) {
                REQUIRE(kept.TryPushBack(mine));
            }
        } else {
            REQUIRE(world.DestroyActor(actor));
            REQUIRE(actors.TryRemoveAt(index));
        }
    }

    void ResolveFirst(uint32 lossPercent) noexcept {
        REQUIRE(flyingCount > 0);
        (void)link.Resolve(*flying[0], Pick(100) >= lossPercent);
        for (usize index = 1; index < flyingCount; ++index) {
            flying[index - 1] = Move(flying[index]);
        }

        flying[--flyingCount].Reset();
    }

    void Transfer(uint32 lossPercent) noexcept {
        if (flyingCount == MaxInFlight) {
            ResolveFirst(lossPercent);
        }

        auto packet = UniquePtr<HeldPacket>::TryMake(link.server.allocator);
        REQUIRE(packet);
        flying[flyingCount] = Move(packet.Value());
        (void)link.HoldSome(*flying[flyingCount++]);
        for (uint32 count = Pick(flyingCount + 1); count > 0; --count) {
            ResolveFirst(lossPercent);
        }

        link.client.receiver->Settle(nullptr, link.client.nowNs);
    }

    PrefabLink link;
    RandomStream random;
    Array<ObjectHandle> actors;
    // 이쪽에 남기고 끝낸 것이다. 이쪽의 handle이다.
    Array<ObjectHandle> kept;
    UniquePtr<HeldPacket> flying[MaxInFlight];
    usize flyingCount = 0;
    uint32 made = 0;
};

} // namespace

TEST(NetPrefab_RandomChangesSettle) {
    uint32 made = 0;
    uint32 keptCount = 0;
    uint32 sameEntity = 0;
    for (uint32 round = 0; round < 60; ++round) {
        const uint32 seed = 0x50524642 + round;
        RandomPrefabs scene(seed);
        PrefabLink& link = scene.link;
        const uint32 lossPercent = 20 * (round % 4);
        bool passed = true;
        for (uint32 step = 0; step < 80 && passed; ++step) {
            for (uint32 change = scene.Pick(4); change > 0; --change) {
                scene.Change();
            }

            link.server.Frame();
            link.client.Frame();
            scene.Transfer(lossPercent);
            passed = link.error == ErrorCode::None;
        }

        while (scene.flyingCount > 0) {
            scene.ResolveFirst(lossPercent);
        }

        for (const Guid& prefab : {Convoys[0], Convoys[1], Loner}) {
            link.clientShelf.Answer(prefab, ErrorCode::None);
        }

        for (const ObjectHandle actor : scene.actors) {
            REQUIRE(link.server.SetReplicated(actor, true));
            REQUIRE(link.server.Configure(actor, NetFilterKind::Always, false));
        }

        link.Settle(5);
        link.client.nowNs += 6'000'000'000;
        link.Settle(5);
        for (const ObjectHandle actor : scene.actors) {
            passed = link.Matches(actor) && link.HasSameParts(actor) && passed;
            const ObjectHandle mine = link.Remote(actor);
            sameEntity += link.Client().GetEntityId(mine) == link.Server().GetEntityId(actor);
        }

        // 서버에 있는 것마다 하나, 그 밖에는 떼어 낸 것뿐이다. 받기 전에 떼어 낸 것도 뒤에 생긴다.
        uint32 followed = 0;
        link.Client().ForEachActor([&](ObjectHandle mine) noexcept {
            followed += link.client.receiver->Find(mine).IsNull() ? 0 : 1;
        });
        passed = passed && followed == scene.actors.Size();
        for (const ObjectHandle mine : scene.kept) {
            passed = passed && link.client.receiver->Find(mine).IsNull();
            keptCount += link.client.IsLive(mine) ? 1 : 0;
        }

        if (!passed) {
            printf("  seed 0x%08x, loss %u%%, error %u, %u followed, %u on the server\n", seed,
                   lossPercent, static_cast<uint32>(link.error), followed,
                   static_cast<uint32>(scene.actors.Size()));
        }

        CHECK(passed);
        made += scene.made;
    }

    // 시험이 보려는 것을 실제로 만들었다.
    CHECK((made > 300 && keptCount > 20 && sameEntity > 60));
}

} // namespace rocks::net::test::net_prefab_random_tests_file
