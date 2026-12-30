#include "NetHostTextTestSupport.h"
#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectOrigin.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <World/PrefabOrigins.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

// prefab Actor를 만드는 도중에 어긋난 것에서 돌아오는 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_recovery_tests_file {

using prefab_expand_test_support::SetBuilder;
using world_fixture::PlacedActor;
using world_fixture::ReplicatedActor;

namespace {

constexpr Guid Single{0x4e505245'46414206ull, 1};
constexpr Guid Parts{0x4e505245'46414206ull, 2};
constexpr Guid SameInstance{0x4e505245'46414206ull, 3};

// 복제하는 것이 더해진 PlacedActor 둘이다.
void PublishParts(PrefabLink& link) noexcept {
    World& source = link.Source();
    ObjectHandle roots[] = {link.Author<PlacedActor>(), link.Author<PlacedActor>()};
    link.Sort(roots);
    for (const ObjectHandle root : roots) {
        (void)AddArm(source, root, RootOf(source, root), Vec3d(0.0, 0.0, 10.0));
        (void)AddMount(source, root, RootOf(source, root), Vec3d(0.0, 0.0, 20.0));
    }

    link.Publish(Parts, roots);
}

// 첫 루트와, 둘째 루트에 더한 component를 지운다.
void RemoveSome(SetBuilder& set, const PrefabArchetype& archetype) noexcept {
    REQUIRE(set.set.removed.TryPushBack(
        set.Archetype(archetype.NodeInfo()[archetype.Roots()[0]].node)));
    for (const uint32 node : archetype.RootComponents(1)) {
        if (archetype.NodeInfo()[node].kind == PrefabNodeKind::Object) {
            REQUIRE(set.set.removed.TryPushBack(set.Archetype(archetype.NodeInfo()[node].node)));
        }
    }

    set.Sort();
}

// 재생성이 옛 객체를 새 객체로 바꾸는 표다.
struct Moves {
    ObjectHandle from[8];
    ObjectHandle to[8];
    usize count = 0;

    void Add(ObjectHandle old, ObjectHandle fresh) noexcept {
        REQUIRE(count < 8);
        from[count] = old;
        to[count++] = fresh;
    }

    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const Moves& self = *static_cast<const Moves*>(user);
        for (usize index = 0; index < self.count; ++index) {
            if (self.from[index] == old) {
                return self.to[index];
            }
        }

        return old;
    }
};

// 편집기처럼 prefab이 더한 component까지 다시 만든다.
ObjectHandle RegenerateWhole(World& world, Allocator& allocator, ObjectHandle old) noexcept {
    const ObjectHandle declared[] = {BaseOf(world, old), ArmOf(world, old), MountOf(world, old)};
    ActorRegenerationRecord record(allocator);
    Array<ComponentRegenerationRecord> added(allocator);
    Array<ObjectHandle> parts(allocator);
    CHECK(world.CaptureActorRegeneration(old, record));
    for (usize index = 0; index < ComponentCountOf(world, old); ++index) {
        const ObjectHandle part = ComponentAt(world, old, index);
        if (part != declared[0] && part != declared[1] && part != declared[2]) {
            CHECK((added.TryEmplaceBack(allocator) && parts.TryPushBack(part)));
            CHECK(world.CaptureComponentRegeneration(part, added[added.Size() - 1]));
        }
    }

    CHECK(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    const ObjectHandle actor = fresh.Value();
    Moves moves;
    moves.Add(old, actor);
    moves.Add(declared[0], BaseOf(world, actor));
    moves.Add(declared[1], ArmOf(world, actor));
    moves.Add(declared[2], MountOf(world, actor));
    for (usize index = 0; index < added.Size(); ++index) {
        auto part = world.AddComponentForRegeneration(actor, added[index].type, added[index]);
        CHECK(part);
        moves.Add(parts[index], part ? part.Value() : ObjectHandle{});
    }

    CHECK(world.RestoreActorRegeneration(actor, record, &Moves::Map, &moves));
    for (usize index = 0; index < added.Size(); ++index) {
        CHECK(world.RestoreComponentRegeneration(moves.to[4 + index], added[index], &Moves::Map,
                                                 &moves));
    }

    CHECK(world.RemapRegeneratedHandles(&Moves::Map, &moves));
    CHECK(world.FinishSpawning(actor));
    world.ReleaseRegenerationSlot(old);
    return actor;
}

} // namespace

// 구조의 해시가 같아도 번호가 이쪽의 prefab에 맞지 않으면 만들지 않는다.
TEST(NetPrefab_ForgedOrigins) {
    for (uint32 forgery = 0; forgery < 6; ++forgery) {
        PrefabLink link;
        PublishConvoy(link);
        const ObjectHandle root = link.Author<ReplicatedActor>();
        link.Publish(Single, Span<const ObjectHandle>(&root, 1));
        const auto of = [&](const Guid& prefab) noexcept {
            NetObjectOrigin origin;
            origin.prefab = prefab;
            origin.layout = link.serverShelf.Get(prefab)->NetLayout();
            origin.instance = prefab == Single ? Guid{} : SameInstance;
            return origin;
        };
        const uint32 far[] = {900};
        NetObjectOrigin origin = of(forgery < 3 ? Convoy : Single);
        if (forgery == 0) {
            origin.root = ConvoySize; // 없는 루트
        } else if (forgery == 1) {
            origin.removedRoots = far;
        } else if (forgery == 2) {
            origin.instance = Guid{}; // 루트가 여럿인데 인스턴스가 없다
        } else if (forgery == 3) {
            origin.instance = SameInstance;
        } else if (forgery == 4) {
            origin.removed = far;
        } else {
            origin.layout ^= 1;
        }

        // 클래스로 만든 Actor를 prefab의 것이라고 한다.
        const ObjectHandle actor = link.server.Spawn(
            forgery < 3 ? GeneratedType<PlacedActor>::Id() : GeneratedType<ReplicatedActor>::Id(),
            false);
        link.Settle(); // 첫 훑기는 복제를 켜지 않은 것의 등록을 푼다
        REQUIRE(link.server.Server().Register({.root = actor, .origin = origin}, {}));
        GameLogCounter logs(NetAllocator());
        link.Settle();
        CHECK(link.Remote(actor).IsNull());
        CHECK(link.client.receiver->Replication().HasTypeMismatch());
        CHECK((logs.errors == 1 && link.clientShelf.asked == 1));
    }

    // 클래스만 다르다.
    PrefabLink link;
    const ObjectHandle root = link.Author<ReplicatedActor>();
    link.Publish(Single, Span<const ObjectHandle>(&root, 1));
    const ObjectHandle actor = link.server.Spawn(GeneratedType<PlacedActor>::Id(), false);
    NetObjectOrigin origin;
    origin.prefab = Single;
    origin.layout = link.serverShelf.Get(Single)->NetLayout();
    link.Settle();
    REQUIRE(link.server.Server().Register({.root = actor, .origin = origin}, {}));
    link.Settle();
    CHECK(link.Remote(actor).IsNull());
    CHECK(link.client.receiver->Replication().HasTypeMismatch());
}

// 지운 루트와 지운 component를 싣는 것도 어느 할당이 실패하든 다음 단계에 이어진다.
TEST(NetPrefab_RemovalsSurviveAllocationFailure) {
    for (const bool replication : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 10'000);
            PrefabLink link;
            PublishParts(link);
            const SharedPtr<const PrefabArchetype> archetype = link.serverShelf.Get(Parts);
            SetBuilder set(link.scene.allocator);
            RemoveSome(set, *archetype);
            SpawnPrefabParams params;
            params.overrides = &set.set;
            const ObjectHandle actor = link.SpawnOne(Parts, params);
            rocks::test::NFailAllocator& failing =
                replication ? link.server.failing : link.client.objects;
            failing.FailOnAttempt(attempt);
            link.server.Frame();
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            for (uint32 step = 0; step < 4; ++step) {
                REQUIRE(link.Step());
            }

            CHECK((link.Matches(actor) && link.HasSameParts(actor)));
            CHECK(link.Client().GetEntityId(link.Remote(actor)) ==
                  link.Server().GetEntityId(actor));
            CHECK(link.error == ErrorCode::None);
        }

        CHECK(failures > 0);
    }
}

// 신원을 기다리는 동안 앞의 것이 떼어지면 새 신원으로 만든다. 오래 걸리면 까닭을 한 번 알린다.
TEST(NetPrefab_TheEarlierEntityMayStay) {
    PrefabLink link;
    PublishConvoy(link);
    SpawnPrefabParams params;
    params.instanceGuid = SameInstance;
    auto first = link.TrySpawn(Convoy, params);
    REQUIRE(first);
    link.Settle();
    const ObjectHandle old = first.Value().actors[0];
    const ObjectHandle before = link.Remote(old);
    const Guid entity = link.Server().GetEntityId(old);
    CHECK(link.server.Stop(old, true));
    for (const ObjectHandle actor : first.Value().actors) {
        REQUIRE(link.Server().DestroyActor(actor));
    }

    link.server.Frame();
    HeldPacket ends;
    link.Hold(ends);
    auto second = link.TrySpawn(Convoy, params);
    REQUIRE(second);
    const ObjectHandle actor = second.Value().actors[0];
    link.server.Frame();
    HeldPacket creates;
    link.Hold(creates);
    CHECK(link.Resolve(creates, true));
    GameLogCounter logs(NetAllocator());
    for (uint32 round = 0; round < 3; ++round) {
        link.client.receiver->Settle(nullptr, link.client.nowNs);
        CHECK((link.client.IsLive(before) && link.Remote(actor).IsNull()));
        link.client.nowNs += 6'000'000'000;
    }

    CHECK((logs.replicationWarnings > 0 && logs.replicationWarnings <= ConvoySize));
    link.Resolve(ends, false);
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK((link.client.IsLive(before) && mine != before));
    CHECK(link.Client().FindActorByEntityId(entity) == before);
    CHECK(link.Client().GetEntityId(mine) != entity);
    CHECK((link.Matches(actor) && link.error == ErrorCode::None));
}

// 이쪽 게임이 같은 신원을 이미 쓰고 있어도 만든다.
TEST(NetPrefab_LocalActorsKeepTheirEntity) {
    PrefabLink link;
    PublishConvoy(link);
    SpawnPrefabParams params;
    params.instanceGuid = SameInstance;
    params.level = link.Client().PersistentLevel();
    auto local =
        SpawnPrefabArchetype(*link.clientShelf.Prefabs(), link.clientShelf.Get(Convoy), params);
    REQUIRE(local);
    params.level = {};
    auto spawned = link.TrySpawn(Convoy, params);
    REQUIRE(spawned);
    link.Settle();
    for (uint32 index = 0; index < ConvoySize; ++index) {
        const ObjectHandle mine = link.Remote(spawned.Value().actors[index]);
        const Guid entity = link.Server().GetEntityId(spawned.Value().actors[index]);
        CHECK((link.client.IsLive(mine) && link.Matches(spawned.Value().actors[index])));
        CHECK(link.Client().FindActorByEntityId(entity) == local.Value().actors[index]);
    }

    CHECK(link.error == ErrorCode::None);
}

// 서버의 편집기가 Actor를 다시 만들어도 클라이언트의 것과 그 component가 그대로 이어진다.
TEST(NetPrefab_RegeneratedActors) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishParts(link);
    auto spawned = link.TrySpawn(Parts);
    REQUIRE(spawned);
    ObjectHandle actor = spawned.Value().actors[1];
    link.Settle();
    for (uint32 round = 0; round < 2; ++round) {
        actor = RegenerateWhole(link.Server(), link.server.allocator, actor);
        REQUIRE(!actor.IsNull());
        link.Settle();
        REQUIRE(link.client.IsLive(link.Remote(actor)));
        CHECK((link.Matches(actor) && link.HasSameParts(actor)));
        CHECK(link.Client().GetEntityId(link.Remote(actor)) == link.Server().GetEntityId(actor));
        MoveActor(link.Server(), actor, Vec3d(10.0 * round, 1.0, 2.0));
        for (usize index = 0; index < ComponentCountOf(link.Server(), actor); ++index) {
            const ObjectHandle part = ComponentAt(link.Server(), actor, index);
            if (link.IsSent(part)) {
                MoveComponent(link.Server(), part, Vec3d(1.0 * index, 2.0 * round, 3.0));
            }
        }

        link.Settle();
        CHECK(link.Matches(actor));
        for (usize index = 0; index < ComponentCountOf(link.Server(), actor); ++index) {
            const ObjectHandle part = ComponentAt(link.Server(), actor, index);
            CHECK((!link.IsSent(part) || link.MatchesPart(part)));
        }
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 시작하는 hook이 다른 prefab을 만들어도 저마다 제 출처로 간다.
TEST(NetPrefab_SpawnedWhileAnotherStarts) {
    struct Chain {
        PrefabLink* link = nullptr;
        uint32 left = 4;
        ObjectHandle made[8] = {};
        uint32 count = 0;
    };
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishParts(link);
    PublishConvoy(link);
    Chain chain{.link = &link};
    PlacedActor::SetHook(
        [](PlacedActor& actor, PlacedActor::Moment moment, void* user) noexcept {
            Chain& self = *static_cast<Chain*>(user);
            if (moment == PlacedActor::Moment::Awake && actor.GetWorld().HasAuthority() &&
                self.left > 0) {
                --self.left;
                auto spawned = self.link->TrySpawn(self.left % 2 == 0 ? Parts : Convoy);
                CHECK(spawned);
                if (spawned && !spawned.Value().actors.IsEmpty()) {
                    self.made[self.count++] = spawned.Value().actors[0];
                }
            }

            return Result<void>::Success();
        },
        &chain);
    auto first = link.TrySpawn(Convoy);
    link.Settle();
    PlacedActor::SetHook(nullptr, nullptr);
    REQUIRE((first && chain.count == 4));
    for (const ObjectHandle actor : first.Value().actors) {
        CHECK((link.Matches(actor) && link.HasSameParts(actor)));
    }

    for (uint32 index = 0; index < chain.count; ++index) {
        CHECK((link.Matches(chain.made[index]) && link.HasSameParts(chain.made[index])));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 서버를 열기 전에 올린 레벨의 Actor는 복제하지 않지만, 없앤 기록은 게임이 켠 대로 남긴다.
TEST(NetPrefab_UnknownLevelsKeepWhatTheGameAsked) {
    ServerWorld server({}, false);
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*server.world, server.types).IsNull());
    REQUIRE(server.Open());
    server.Frame();
    server.Send();
    const ObjectHandle placed = server.world->FindActorByEntityId(saved.entities[LevelPlain]);
    REQUIRE(!placed.IsNull());
    CHECK(!server.Has(placed));
    CHECK(server.world->TellsClientsOfDestroy(placed));
}

} // namespace rocks::net::test::net_prefab_recovery_tests_file
