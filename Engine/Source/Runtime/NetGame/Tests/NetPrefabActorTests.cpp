#include "NetHostTextTestSupport.h"
#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

// 실행 중에 prefab으로 만든 Actor의 복제 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_actor_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;

namespace {

constexpr Guid Car{0x4e505245'46414201ull, 1};
constexpr Guid SomeInstance{0x4e505245'46414201ull, 3};

// 선언한 셋에 셋을 더한 차다. 더한 것은 표지만 켠 arm, 복제 필드가 있는 mount, 복제하지 않는
// arm이다.
struct CarParts {
    ObjectHandle actor;
    ObjectHandle flagged;
    ObjectHandle mount;
    ObjectHandle plain;
};

CarParts AuthorCar(PrefabLink& link) noexcept {
    World& source = link.Source();
    CarParts car;
    car.actor = link.Author<PlacedActor>();
    const ObjectHandle root = RootOf(source, car.actor);
    car.flagged = AddArm(source, car.actor, root, Vec3d(0.0, 0.0, 40.0));
    car.mount = AddMount(source, car.actor, car.flagged, Vec3d(5.0, 0.0, 0.0));
    car.plain = AddArm(source, car.actor, root, Vec3d(0.0, 7.0, 0.0), false);
    CHECK(
        source.With<PlacedMount>(car.mount, [](PlacedMount& value) noexcept { value.charge = 5; }));
    return car;
}

int32 ChargeOf(World& world, ObjectHandle mount) noexcept {
    auto charge =
        world.With<PlacedMount>(mount, [](PlacedMount& value) noexcept { return value.charge; });
    CHECK(charge);
    return charge ? charge.Value() : -1;
}

} // namespace

// prefab이 더한 component까지 하나씩 있고, 어느 것이든 서버를 따라간다. 복제하지 않는 값은
// prefab의 것이다.
TEST(NetPrefab_OneActorFollows) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    const CarParts author = AuthorCar(link);
    link.Publish(Car, Span<const ObjectHandle>(&author.actor, 1));
    SpawnPrefabParams params;
    params.transform.translation = Vec3d(10.0, 20.0, 30.0);
    const ObjectHandle car = link.SpawnOne(Car, params);
    link.Settle();
    const ObjectHandle mine = link.Remote(car);
    REQUIRE(link.client.IsLive(mine));
    CHECK((link.HasSameParts(car) && link.Matches(car)));
    CHECK(!link.client.HasAuthority(mine));
    // 루트가 하나면 신원을 싣지 않는다.
    CHECK(link.Client().GetEntityId(mine) != link.Server().GetEntityId(car));

    const usize count = ComponentCountOf(link.Server(), car);
    uint32 followed = 0;
    for (uint32 round = 0; round < 3; ++round) {
        for (usize index = 0; index < count; ++index) {
            const ObjectHandle part = ComponentAt(link.Server(), car, index);
            CHECK((!link.IsSent(part) || link.MatchesPart(part)));
        }

        for (usize index = 0; index < count; ++index) {
            const ObjectHandle part = ComponentAt(link.Server(), car, index);
            if (link.IsSent(part)) {
                MoveComponent(link.Server(), part, Vec3d(3.0 * round, 1.0 * index, 2.0));
                ++followed;
            }
        }

        MoveActor(link.Server(), car, Vec3d(-50.0 * round, 0.0, 9.0));
        link.Settle();
        CHECK((link.HasSameParts(car) && link.Matches(car)));
    }

    CHECK(followed == 3 * 3); // 선언한 mount와 더한 둘
    // 더한 mount의 처음 값과 바뀐 값이다.
    uint32 mounts = 0;
    for (usize index = 0; index < count; ++index) {
        const ObjectHandle part = ComponentAt(link.Server(), car, index);
        if (!link.Server().With<PlacedMount>(part, [](PlacedMount&) noexcept {})) {
            continue;
        }

        const ObjectHandle here = link.RemoteOf(part);
        CHECK(ChargeOf(link.Client(), here) == ChargeOf(link.Server(), part));
        CHECK(link.Server().With<PlacedMount>(
            part, [](PlacedMount& value) noexcept { value.charge = 77; }));
        MarkField(link.Server(), part, "charge");
        link.Settle();
        CHECK(ChargeOf(link.Client(), here) == 77);
        ++mounts;
    }

    CHECK(mounts == 2);
    // 실행 중에 더한 것은 그 뒤에 온다.
    const ObjectHandle late =
        AddArm(link.Server(), car, RootOf(link.Server(), car), Vec3d(1.0, 2.0, 3.0));
    link.Settle();
    CHECK((link.MatchesPart(late) && link.HasSameParts(car)));
    REQUIRE(link.Server().DestroyActor(car));
    link.Settle();
    CHECK(!link.client.IsLive(mine));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 한 인스턴스의 Actor가 어느 차례로 오든 서버와 같은 Entity ID를 갖고 서로 붙는다.
TEST(NetPrefab_RootsArriveInAnyOrder) {
    constexpr uint32 Orders[][ConvoySize] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                             {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    for (const bool fixedInstance : {false, true}) {
        for (const auto& order : Orders) {
            GameLogCounter logs(NetAllocator());
            PrefabLink link;
            PublishConvoy(link, false);
            SpawnPrefabParams params;
            params.instanceGuid = fixedInstance ? SomeInstance : Guid{};
            auto spawned = link.TrySpawn(Convoy, params);
            REQUIRE(spawned && spawned.Value().actors.Size() == ConvoySize);
            const Array<ObjectHandle>& actors = spawned.Value().actors;
            for (const uint32 index : order) {
                CHECK(link.server.SetReplicated(actors[index], true));
                CHECK(link.Step());
                CHECK(link.client.IsLive(link.Remote(actors[index])));
            }

            link.Settle();
            for (const ObjectHandle actor : actors) {
                CHECK((link.Matches(actor) && link.HasSameParts(actor)));
                const ObjectHandle mine = link.Remote(actor);
                CHECK(link.Client().GetEntityId(mine) == link.Server().GetEntityId(actor));
                CHECK(link.Client().FindActorByEntityId(link.Server().GetEntityId(actor)) == mine);
            }

            MoveActor(link.Server(), actors[0], Vec3d(0.0, 0.0, 500.0));
            link.Settle();
            for (const ObjectHandle actor : actors) {
                CHECK(link.Matches(actor));
            }

            // 하나만 없애도 나머지는 남는다.
            const ObjectHandle first = link.Remote(actors[order[0]]);
            REQUIRE(link.Server().DestroyActor(actors[order[0]]));
            link.Settle();
            CHECK(!link.client.IsLive(first));
            CHECK(link.client.IsLive(link.Remote(actors[order[1]])));
            CHECK(link.client.IsLive(link.Remote(actors[order[2]])));
            CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
        }
    }
}

// 범위를 나갔다 돌아온 것은 새로 만들지만 Entity ID는 같다.
TEST(NetPrefab_ReturnsToScopeWithItsEntity) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[1];
    link.Settle();
    const Guid entity = link.Server().GetEntityId(actor);
    for (uint32 round = 0; round < 3; ++round) {
        const ObjectHandle before = link.Remote(actor);
        REQUIRE(link.client.IsLive(before));
        CHECK(link.server.Configure(actor, NetFilterKind::OwnerOnly, false));
        link.Settle();
        CHECK(!link.client.IsLive(before));
        CHECK(link.Client().FindActorByEntityId(entity).IsNull());
        CHECK(link.server.Configure(actor, NetFilterKind::Always, false));
        link.Settle();
        const ObjectHandle after = link.Remote(actor);
        CHECK((after != before && link.Client().GetEntityId(after) == entity));
        CHECK((link.Matches(actor) && link.HasSameParts(actor)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 복제를 열기 전에 만든 것은 출처를 모른다.
TEST(NetPrefab_RefusesActorsFromBeforeTheServerOpened) {
    PrefabAuthor author;
    ServerWorld server({}, false);
    PrefabShelf shelf(*server.world, server.types, server.names, server.objects);
    const ObjectHandle root = author.Author<PlacedActor>();
    Array<UniquePtr<PrefabArchetypeInput>> inputs(author.scene.allocator);
    REQUIRE(inputs.TryPushBack(
        author.scene.PlainInput(Span<const ObjectHandle>(&root, 1), AssetId{Car})));
    shelf.Put(author.scene.allocator, inputs);
    SpawnPrefabParams params;
    params.level = server.world->PersistentLevel();
    auto before = SpawnPrefabArchetype(*shelf.Prefabs(), shelf.Get(Car), params);
    REQUIRE(before);
    GameLogCounter logs(NetAllocator());
    REQUIRE(server.Open());
    server.Frame();
    server.Send();
    CHECK(!server.Has(before.Value().actors[0]));
    CHECK(logs.errors == 1);
    StringBuilder<> text(NetAllocator());
    server.replication->WhyNotReplicated(before.Value().actors[0], text);
    CHECK(Has(text.View(), "before the server opened"));
    auto after = SpawnPrefabArchetype(*shelf.Prefabs(), shelf.Get(Car), params);
    REQUIRE(after);
    server.Frame();
    server.Send();
    CHECK(server.Has(after.Value().actors[0]));
    CHECK(logs.errors == 1);
}

// 두 쪽의 prefab이 다르면 만들지 않고 콘텐츠가 다르다고 한다.
TEST(NetPrefab_DifferentContentIsAMismatch) {
    for (uint32 difference = 0; difference < 3; ++difference) {
        PrefabLink link;
        const ObjectHandle plain[] = {link.Author<PlacedActor>(), link.Author<PlacedActor>()};
        const CarParts car = AuthorCar(link);
        const ObjectHandle other = link.Author<ReplicatedActor>();
        link.Publish(Car, Span<const ObjectHandle>(plain, 1), PrefabLink::Sides::Server);
        const Span<const ObjectHandle> here = difference == 0 ? Span<const ObjectHandle>(plain)
                                              : difference == 1
                                                  ? Span<const ObjectHandle>(&car.actor, 1)
                                                  : Span<const ObjectHandle>(&other, 1);
        link.Publish(Car, here, PrefabLink::Sides::Client);
        GameLogCounter logs(NetAllocator());
        const ObjectHandle actor = link.SpawnOne(Car);
        link.Settle();
        CHECK(link.Remote(actor).IsNull());
        CHECK(link.client.receiver->Replication().HasTypeMismatch());
        CHECK(logs.errors == 1);
        CHECK(link.clientShelf.asked == 1); // 다시 만들지 않는다
    }
}

// 에셋을 읽는 동안 온 값은 쌓이고, 다 읽으면 마지막 것으로 만든다.
TEST(NetPrefab_WaitsForTheAsset) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    link.clientShelf.Answer(Convoy, ErrorCode::NotReady);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const Array<ObjectHandle>& actors = spawned.Value().actors;
    const auto wait = [&]() noexcept {
        link.Settle();
        for (const ObjectHandle actor : actors) {
            CHECK((link.Server().IsPendingDestroy(actor) || link.Remote(actor).IsNull()));
        }
    };
    wait();
    CHECK(link.client.receiver->Replication().CountWaitingFor(Convoy) == ConvoySize);
    CHECK(link.client.receiver->Replication().CountWaitingFor(Car) == 0);
    for (uint32 round = 1; round < 4; ++round) {
        MoveActor(link.Server(), actors[0], Vec3d(11.0 * round, 0.0, 0.0));
        wait();
    }

    // 기다리는 동안 없앤 것은 만들지 않는다.
    REQUIRE(link.Server().DestroyActor(actors[2]));
    wait();
    CHECK(link.client.receiver->Replication().CountWaitingFor(Convoy) == ConvoySize - 1);
    link.clientShelf.Answer(Convoy, ErrorCode::None);
    link.Settle();
    CHECK((link.Matches(actors[0]) && link.Matches(actors[1])));
    CHECK(link.client.receiver->Replication().CountWaitingFor(Convoy) == 0);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 읽는 동안 떼어 낸 것은 만든 뒤에 놓는다.
TEST(NetPrefab_DetachedWhileLoading) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    link.clientShelf.Answer(Convoy, ErrorCode::NotReady);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    const Guid entity = link.Server().GetEntityId(actor);
    link.Settle();
    MoveActor(link.Server(), actor, Vec3d(0.0, 44.0, 0.0));
    link.Settle();
    CHECK(link.server.Stop(actor, true));
    link.Settle();
    CHECK(link.Client().FindActorByEntityId(entity).IsNull());
    link.clientShelf.Answer(Convoy, ErrorCode::None);
    link.Settle();
    const ObjectHandle mine = link.Client().FindActorByEntityId(entity);
    REQUIRE(link.client.IsLive(mine));
    CHECK(link.client.receiver->Find(mine).IsNull());
    CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(0.0, 44.0, 0.0), WorldTolerance));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 쓸 수 없는 에셋의 객체는 버리고 객체마다 알리지 않는다. 연결은 그대로다.
TEST(NetPrefab_UnusableAssets) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    link.clientShelf.Answer(Convoy, ErrorCode::NotFound);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle other = link.Add();
    link.Settle();
    for (const ObjectHandle actor : spawned.Value().actors) {
        CHECK(link.Remote(actor).IsNull());
        REQUIRE(link.Server().DestroyActor(actor));
    }

    CHECK(link.Matches(other));
    link.Settle();
    CHECK(link.clientShelf.asked == ConvoySize);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    CHECK(!link.client.receiver->Replication().HasTypeMismatch());
}

// 같은 신원의 새 것이 앞의 것의 파괴보다 먼저 닿으면 기다린다. 신원이 둘이 되지 않는다.
TEST(NetPrefab_WaitsForTheEarlierEntity) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    SpawnPrefabParams params;
    params.instanceGuid = SomeInstance;
    auto first = link.TrySpawn(Convoy, params);
    REQUIRE(first);
    link.Settle();
    const ObjectHandle before = link.Remote(first.Value().actors[0]);
    const Guid entity = link.Server().GetEntityId(first.Value().actors[0]);
    REQUIRE(link.client.IsLive(before));
    for (const ObjectHandle actor : first.Value().actors) {
        REQUIRE(link.Server().DestroyActor(actor));
    }

    link.server.Frame();
    HeldPacket destroys;
    link.Hold(destroys);
    auto second = link.TrySpawn(Convoy, params);
    REQUIRE(second);
    const ObjectHandle actor = second.Value().actors[0];
    CHECK(link.Server().GetEntityId(actor) == entity);
    link.server.Frame();
    HeldPacket creates;
    link.Hold(creates);
    CHECK(link.Resolve(creates, true));
    link.client.receiver->Settle(nullptr, link.client.nowNs);
    CHECK((link.client.IsLive(before) && link.Remote(actor).IsNull()));
    StringBuilder<> text(NetAllocator());
    CHECK(link.client.receiver->Replication().DescribeObject(
        link.server.Find(actor), {.nowNs = link.client.nowNs + 1}, text));
    CHECK(Has(text.View(), "entity ID"));

    link.Resolve(destroys, false);
    link.Settle();
    CHECK(!link.client.IsLive(before));
    for (const ObjectHandle made : second.Value().actors) {
        CHECK((link.Matches(made) && link.HasSameParts(made)));
        CHECK(link.Client().GetEntityId(link.Remote(made)) == link.Server().GetEntityId(made));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 떼어 낸 것이 신원을 갖고 있으면 다시 받는 것은 새 신원으로 만든다.
TEST(NetPrefab_KeptActorsKeepTheirEntity) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    const Guid entity = link.Server().GetEntityId(actor);
    link.Settle();
    const ObjectHandle kept = link.Remote(actor);
    CHECK(link.server.Stop(actor, true));
    link.Settle();
    REQUIRE(link.client.IsLive(kept));
    CHECK(link.server.SetReplicated(actor, true));
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    CHECK((link.client.IsLive(mine) && mine != kept));
    CHECK(link.Client().GetEntityId(mine) != entity);
    CHECK(link.Client().FindActorByEntityId(entity) == kept);
    CHECK(link.Matches(actor));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 등록하고 만드는 동안 어느 할당이 실패해도 다음 단계에 이어진다. 두 번 만들지 않고, 만들지 못한
// 채 끝나지 않는다.
TEST(NetPrefab_SurvivesAllocationFailure) {
    enum class Memory : uint8 {
        ClientObjects,
        ServerObjects,
        Replication
    };
    for (const Memory memory :
         {Memory::ClientObjects, Memory::ServerObjects, Memory::Replication}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 10'000);
            GameLogCounter logs(NetAllocator());
            PrefabLink link;
            PublishConvoy(link);
            auto spawned = link.TrySpawn(Convoy);
            REQUIRE(spawned);
            rocks::test::NFailAllocator& failing =
                memory == Memory::ClientObjects   ? link.client.objects
                : memory == Memory::ServerObjects ? link.server.objects
                                                  : link.server.failing;
            failing.FailOnAttempt(attempt);
            link.server.Frame();
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            for (uint32 step = 0; step < 4; ++step) {
                REQUIRE(link.Step());
            }

            for (const ObjectHandle actor : spawned.Value().actors) {
                CHECK((link.Matches(actor) && link.HasSameParts(actor)));
                CHECK(link.Client().GetEntityId(link.Remote(actor)) ==
                      link.Server().GetEntityId(actor));
            }

            uint32 count = 0;
            link.Client().ForEachActor([&](ObjectHandle) noexcept { ++count; });
            uint32 expected = 0;
            link.Server().ForEachActor([&](ObjectHandle) noexcept { ++expected; });
            // 서버가 이번 틱에 읽지 못한 것은 한 번 알리고 다음 틱에 읽는다.
            const uint32 allowed = memory == Memory::Replication ? 1 : 0;
            if (count != expected || link.error != ErrorCode::None || logs.errors > allowed) {
                printf("  memory %u attempt %llu: %u actors (%u expected), error %u, %s\n",
                       static_cast<uint32>(memory), static_cast<unsigned long long>(attempt), count,
                       expected, static_cast<uint32>(link.error), logs.last);
                CHECK(false);
            }
        }

        CHECK(failures > 0);
    }
}

} // namespace rocks::net::test::net_prefab_actor_tests_file
