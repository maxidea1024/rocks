#include "NetHostTextTestSupport.h"
#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectOrigin.h>
#include <NetReplication/NetSchema.h>
#include <Prefab/PrefabResolve.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

// 클라이언트가 만들 수 없는 prefab Actor를 거절하는 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_refusal_tests_file {

using prefab_expand_test_support::SetBuilder;
using world_fixture::PlacedActor;
using world_fixture::ReplicatedActor;

namespace {

constexpr Guid Big{0x4e505245'46414205ull, 1};
constexpr Guid Base{0x4e505245'46414205ull, 2};
constexpr Guid Added{0x4e505245'46414205ull, 3};
constexpr Guid AddedInstance{0x4e505245'46414205ull, 4};
constexpr Guid Frame[] = {{0x4e505245'46414205ull, 5}, {0x4e505245'46414205ull, 6}};

// actor를 복제하지 않고 까닭을 적었는지다.
bool IsRefused(PrefabLink& link, ObjectHandle actor, StringView why) noexcept {
    StringBuilder<> text(NetAllocator());
    link.server.replication->WhyNotReplicated(actor, text);
    const bool refused = !link.server.Has(actor) && Has(text.View(), why);
    if (!refused) {
        printf("  %.*s\n", static_cast<int>(text.View().ByteCount()), text.View().Data());
    }

    return refused;
}

// make가 만든 것을 거절하고 오류를 한 번만 남긴다. 다시 만들어도, 복제를 껐다 켜도 같다. 옆의
// 보통 Actor는 그대로 간다.
template <typename Make>
void CheckRefused(PrefabLink& link, StringView why, const Make& make) noexcept {
    GameLogCounter logs(NetAllocator());
    const ObjectHandle beside = link.Add();
    for (uint32 round = 0; round < 2; ++round) {
        Result<PrefabSpawnResult> spawned = make();
        REQUIRE((spawned && !spawned.Value().actors.IsEmpty()));
        link.Settle();
        const ObjectHandle actor = spawned.Value().actors[0];
        CHECK(IsRefused(link, actor, why));
        CHECK(link.server.SetReplicated(actor, false));
        CHECK(link.server.SetReplicated(actor, true));
        link.Settle();
        CHECK(IsRefused(link, actor, why));
        for (const ObjectHandle each : spawned.Value().actors) {
            REQUIRE(link.Server().DestroyActor(each));
        }

        link.Settle();
        CHECK((logs.errors == 1 && logs.warnings == 0));
    }

    CHECK((link.Matches(beside) && link.error == ErrorCode::None));
}

} // namespace

// 다른 틀로 Entity ID를 정한 것은 클라이언트가 같은 ID를 구할 수 없다.
TEST(NetPrefab_RefusesEntityFrames) {
    PrefabLink link;
    PublishConvoy(link);
    uint64 next = 0;
    CheckRefused(link, "entity frame", [&]() noexcept {
        SpawnPrefabParams params;
        params.instanceGuid = Guid{0x5245'4655'5345ull, ++next};
        params.entityFrame = Frame;
        return link.TrySpawn(Convoy, params);
    });
}

// 에셋이 아닌 원형은 클라이언트가 찾을 길이 없다.
TEST(NetPrefab_RefusesArchetypesWithoutAnAsset) {
    PrefabLink link;
    const ObjectHandle root = link.Author<PlacedActor>();
    auto input = link.scene.PlainInput(Span<const ObjectHandle>(&root, 1), AssetId{});
    REQUIRE(input);
    auto archetype = ResolvePrefabArchetype(link.scene.allocator, link.server.types,
                                            ClassDefaultsConfiguration::Editor, Move(*input.Get()));
    REQUIRE(archetype);
    CheckRefused(link, "not loaded from an asset", [&]() noexcept {
        SpawnPrefabParams params;
        params.level = link.Server().PersistentLevel();
        return SpawnPrefabArchetype(*link.serverShelf.Prefabs(), archetype.Value(), params);
    });
}

// 인스턴스에 다른 prefab을 더했으면 구조가 에셋의 것과 다르다.
TEST(NetPrefab_RefusesInstancesWithAddedPrefabs) {
    PrefabLink link;
    const ObjectHandle root = link.Author<PlacedActor>();
    const ObjectHandle extra = link.Author<PlacedActor>();
    link.Publish(Base, Span<const ObjectHandle>(&root, 1));
    link.Publish(Added, Span<const ObjectHandle>(&extra, 1));
    SetBuilder set(link.scene.allocator);
    REQUIRE(set.AddNested(AddedInstance, AssetId{Added}, 50.0) != 0);
    const SharedPtr<const PrefabArchetype> nested[] = {link.serverShelf.Get(Added)};
    auto layered =
        MakePrefabLayeredArchetype(link.scene.allocator, link.server.types, &link.server.names,
                                   link.serverShelf.Get(Base), set.set, nested, nullptr);
    REQUIRE(layered);
    CheckRefused(link, "adds another prefab", [&]() noexcept {
        SpawnPrefabParams params;
        params.level = link.Server().PersistentLevel();
        params.tracked = true;
        params.overrides = &set.set;
        return SpawnPrefabArchetype(*link.serverShelf.Prefabs(), layered.Value(), params);
    });
}

// 복제하는 부분이 상한을 넘으면 거절한다. 꼭 맞으면 간다.
TEST(NetPrefab_RefusesTooManyParts) {
    // 자기와 NetTransform, 선언한 mount다.
    constexpr uint32 Fixed = 3;
    for (const uint32 over : {0u, 1u}) {
        PrefabLink link;
        World& source = link.Source();
        const ObjectHandle root = link.Author<PlacedActor>();
        for (uint32 index = 0; index < NetMaxObjectParts - Fixed + over; ++index) {
            (void)AddMount(source, root, RootOf(source, root), Vec3d(index, 0.0, 0.0));
        }

        link.Publish(Big, Span<const ObjectHandle>(&root, 1));
        if (over != 0) {
            CheckRefused(link, "CapacityExceeded", [&]() noexcept { return link.TrySpawn(Big); });
            continue;
        }

        const ObjectHandle actor = link.SpawnOne(Big);
        link.Settle(12);
        CHECK((link.Matches(actor) && link.HasSameParts(actor)));
        CHECK(link.error == ErrorCode::None);
    }
}

// 배치 번호가 닿지 않는 component가 있으면 거절한다. 복제하지 않는 것도 센다.
TEST(NetPrefab_RefusesTooManyComponents) {
    PrefabLink link;
    World& source = link.Source();
    const ObjectHandle root = link.Author<PlacedActor>();
    const usize declared = ComponentCountOf(source, root);
    for (usize index = declared; index < NetObjectOrigin::MaxPlacedIndex + 1; ++index) {
        (void)AddArm(source, root, RootOf(source, root), Vec3d::Zero(), false);
    }

    link.Publish(Big, Span<const ObjectHandle>(&root, 1));
    CheckRefused(link, "more than 1023 components", [&]() noexcept { return link.TrySpawn(Big); });
}

// 루트 번호가 닿지 않는 prefab은 거절한다. 꼭 맞으면 끝의 것까지 온다.
TEST(NetPrefab_RefusesTooManyRoots) {
    for (const uint32 over : {0u, 1u}) {
        PrefabLink link;
        Array<ObjectHandle> roots(link.scene.allocator);
        for (uint32 index = 0; index < NetObjectOrigin::MaxRoots + over; ++index) {
            REQUIRE(roots.TryPushBack(link.Author<ReplicatedActor>(over != 0)));
        }

        link.Publish(Big, roots.View());
        if (over != 0) {
            CheckRefused(link, "more than 1024 actors",
                         [&]() noexcept { return link.TrySpawn(Big); });
            continue;
        }

        auto spawned = link.TrySpawn(Big);
        REQUIRE(spawned);
        for (const uint32 index : {0u, NetObjectOrigin::MaxRoots - 1}) {
            CHECK(link.server.SetReplicated(spawned.Value().actors[index], true));
        }

        link.Settle();
        for (const uint32 index : {0u, NetObjectOrigin::MaxRoots - 1}) {
            const ObjectHandle actor = spawned.Value().actors[index];
            REQUIRE(link.client.IsLive(link.Remote(actor)));
            CHECK(link.Client().GetEntityId(link.Remote(actor)) ==
                  link.Server().GetEntityId(actor));
        }

        CHECK(link.error == ErrorCode::None);
    }
}

} // namespace rocks::net::test::net_prefab_refusal_tests_file
