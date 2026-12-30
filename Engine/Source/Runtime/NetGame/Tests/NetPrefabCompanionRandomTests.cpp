#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 딸린 것이 든 prefab 여럿을 만들고 없애고 붙이고 떼고 켜고 끄며 패킷을 잃는다. 멈추면 두 World의
// 것이 같아야 한다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_companion_random_tests_file {

namespace {

constexpr usize MaxInFlight = 3;
constexpr usize MaxActors = 14;
constexpr CrewMember Members[] = {{.replicated = true},
                                  {.parent = 0},
                                  {.parent = 1},
                                  {.parent = 0, .createOnClients = false},
                                  {.parent = 3}};

struct RandomCrews {
    explicit RandomCrews(uint32 seed, bool here) noexcept
        : random(seed), actors(link.server.allocator), changesHere(here) {
        link.Build(Members);
        auto added = link.server.Server().AddGroup("Crew");
        REQUIRE(added);
        group = added.Value();
    }

    uint32 Pick(usize count) noexcept {
        return random.NextUInt32Below(static_cast<uint32>(count));
    }

    void Spawn() noexcept {
        link.Launch();
        REQUIRE(actors.TryAppend(Span<const ObjectHandle>(link.crew, link.size)));
    }

    void ChangeHere() noexcept {
        const ObjectHandle actor = actors[Pick(actors.Size())];
        const ObjectHandle mine = link.Remote(actor);
        if (!link.server.Server().IsCompanion(link.server.Find(actor)) ||
            !link.client.IsLive(mine)) {
            return;
        }

        if (Pick(2) == 0) {
            REQUIRE(link.Client().DestroyActor(mine));
        } else {
            DetachActor(link.Client(), mine);
        }

        ++localChanges;
    }

    void Change() noexcept {
        World& world = link.Server();
        if (actors.IsEmpty() || (actors.Size() + MaxCrew <= MaxActors && Pick(5) == 0)) {
            Spawn();
            return;
        }

        const usize index = Pick(actors.Size());
        const ObjectHandle actor = actors[index];
        const uint32 kind = Pick(23);
        if (kind < 3) {
            // 인자의 계산 순서는 컴파일러마다 다르므로 하나씩 뽑는다.
            const double x = Pick(4'000);
            const double y = Pick(4'000);
            const double z = Pick(4'000);
            MoveActor(world, actor, Vec3d(x, y, z));
        } else if (kind < 9) {
            const ObjectHandle other = actors[Pick(actors.Size())];
            const ObjectHandle target = Pick(2) == 0 ? ArmOf(world, other) : MountOf(world, other);
            (void)world.With<SceneComponent>(
                RootOf(world, actor), [&](SceneComponent& root) noexcept {
                    return root.AttachTo(target, AttachmentRules::KeepRelativeTransform(),
                                         Pick(3) == 0 ? StringView("Grip") : StringView());
                });
        } else if (kind == 9) {
            DetachActor(world, actor);
        } else if (kind < 12) {
            REQUIRE(link.server.SetReplicated(actor, Pick(2) == 0));
        } else if (kind < 14) {
            const NetFilterKind filter =
                Pick(2) == 0 ? NetFilterKind::OwnerOnly : NetFilterKind::Always;
            REQUIRE(link.server.Configure(actor, filter, Pick(4) == 0));
        } else if (kind == 14) {
            // 등록되지 않은 것과 딸린 것에도 정한다.
            REQUIRE(
                link.server.replication->SetActorGroup(actor, Pick(2) == 0 ? group : NetGroupId{}));
        } else if (kind == 15) {
            REQUIRE(link.server.Server().SetGroupMember(group, link.connection, Pick(2) == 0));
        } else if (kind == 16) {
            ++stops;
            REQUIRE(link.server.Stop(actor, true));
        } else if (kind == 17) {
            if (changesHere) {
                ChangeHere();
            }
        } else if (kind < 20) {
            REQUIRE(world.DestroyActor(actor));
            REQUIRE(actors.TryRemoveAt(index));
        } else {
            // 루트가 아닌 것을 옮긴다. 거기에 붙은 것은 스스로 움직이지 않았다.
            const ObjectHandle other = actors[Pick(actors.Size())];
            const ObjectHandle to = Pick(3) == 0 ? RootOf(world, actor) : MountOf(world, other);
            partMoves += AttachPart(world, ArmOf(world, actor), to) ? 1 : 0;
        }
    }

    // 옮긴 것을 제자리에 돌린다. 이쪽 World에서는 옮기지 않았으므로 돌려야 견줄 수 있다. 붙은 곳이
    // 없어지면 World가 월드 자리를 지키며 떼므로 상대 값도 달라져 있다.
    void RestoreParts() noexcept {
        World& world = link.Server();
        Transform saved;
        REQUIRE(link.Source().With<SceneComponent>(
            ArmOf(link.Source(), link.authored[0]),
            [&](SceneComponent& scene) noexcept { saved = scene.RelativeTransform(); }));
        for (const ObjectHandle actor : actors) {
            const ObjectHandle root = RootOf(world, actor);
            if (!AttachPart(world, ArmOf(world, actor), root)) {
                DetachActor(world, actor);
                REQUIRE(AttachPart(world, ArmOf(world, actor), root));
            }

            REQUIRE(world.With<SceneComponent>(
                ArmOf(world, actor),
                [&](SceneComponent& scene) noexcept { return scene.SetRelativeTransform(saved); }));
        }
    }

    bool FollowLeaders() noexcept {
        bool same = true;
        for (const ObjectHandle actor : actors) {
            same = link.HasLeadersAudience(actor) && same;
        }

        return same;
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

    CrewLink link;
    RandomStream random;
    Array<ObjectHandle> actors;
    // 이쪽 게임도 딸린 것을 떼고 없앤다. 그러면 그것과 거기에 붙을 것의 끝을 견줄 수 없다.
    bool changesHere;
    NetGroupId group;
    UniquePtr<HeldPacket> flying[MaxInFlight];
    usize flyingCount = 0;
    uint32 localChanges = 0;
    uint32 stops = 0;
    uint32 partMoves = 0;
};

} // namespace

TEST(NetPrefabCompanion_RandomChangesSettle) {
    uint32 companions = 0;
    uint32 replicated = 0;
    uint32 attached = 0;
    uint32 localChanges = 0;
    uint32 stops = 0;
    uint32 partMoves = 0;
    uint32 failures = 0;
    for (uint32 round = 0; round < 120; ++round) {
        const uint32 seed = 0x434f4d52 + round;
        const bool here = round % 3 == 0;
        RandomCrews scene(seed, here);
        CrewLink& link = scene.link;
        const uint32 lossPercent = 20 * (round % 4);
        // 서버가 담는 패스에서 가끔 할당이 실패한다.
        const bool starves = round % 5 == 1;
        GameLogCounter logs(NetAllocator());
        // 복제하지 않는 부품을 다른 Actor로 옮긴 채 생성 레코드를 보내면 알린다.
        logs.expectedText = "turn on Replicated for the component";
        bool passed = true;
        for (uint32 step = 0; step < 80 && passed; ++step) {
            for (uint32 change = scene.Pick(4); change > 0; --change) {
                scene.Change();
            }

            const uint64 attempt = 1 + scene.Pick(40);
            if (starves) {
                link.server.failing.FailOnAttempt(attempt);
            }

            link.server.Frame();
            link.server.Send();
            failures += starves && link.server.failing.Attempts() >= attempt ? 1 : 0;
            link.server.failing.DisableFailure();
            link.client.Frame();
            scene.Transfer(lossPercent);
            passed = link.error == ErrorCode::None && (starves || scene.FollowLeaders());
        }

        while (scene.flyingCount > 0) {
            scene.ResolveFirst(lossPercent);
        }

        link.Settle();
        passed = scene.FollowLeaders() && passed;
        scene.RestoreParts();
        REQUIRE(link.server.Server().SetGroupMember(scene.group, link.connection, true));
        for (const ObjectHandle actor : scene.actors) {
            REQUIRE(link.server.Configure(actor, NetFilterKind::Always, false));
        }

        link.Settle(5);
        link.client.nowNs += 6'000'000'000;
        link.Settle(5);
        uint32 expected = 0;
        for (const ObjectHandle actor : scene.actors) {
            const NetObjectId id = link.server.Find(actor);
            if (id.IsNull()) {
                continue;
            }

            if (!link.server.Server().IsCompanion(id)) {
                ++expected;
                ++replicated;
                passed = link.Matches(actor) && passed;
            } else if (!here) {
                ++expected;
                ++companions;
                passed = link.HasSameParent(actor) && passed;
                attached += ParentOf(link.Server(), RootOf(link.Server(), actor)).IsNull() ? 0 : 1;
            } else {
                expected += link.client.IsLive(link.Remote(actor)) ? 1 : 0;
            }
        }

        uint32 followed = 0;
        link.Client().ForEachActor([&](ObjectHandle mine) noexcept {
            const bool live = link.client.IsLive(mine);
            followed += live && !link.client.receiver->Find(mine).IsNull() ? 1 : 0;
        });
        // 딸린 것은 붙은 곳과 받는 연결이 언제나 같다.
        passed = passed && link.apart == 0;
        // 이쪽 게임이 바꾸지 않았으면 우리 쪽에 알릴 일이 없다.
        const bool quiet = here || starves || (logs.warnings == 0 && logs.errors == 0);
        passed = passed && quiet && followed == expected;
        if (!passed) {
            printf("  seed 0x%08x, loss %u%%, error %u, %u followed, %u expected, %s\n", seed,
                   lossPercent, static_cast<uint32>(link.error), followed, expected, logs.last);
        }

        CHECK(passed);
        localChanges += scene.localChanges;
        stops += scene.stops;
        partMoves += scene.partMoves;
    }

    // 시험이 보려는 것을 실제로 만들었다.
    if (companions < 100 || replicated < 100 || attached < 50 || localChanges < 50 || stops < 100 ||
        partMoves < 100 || failures < 30) {
        printf("  %u companions, %u replicated, %u attached, %u local changes, %u stops, "
               "%u part moves, %u failures\n",
               companions, replicated, attached, localChanges, stops, partMoves, failures);
        CHECK(false);
    }
}

} // namespace rocks::net::test::net_prefab_companion_random_tests_file
