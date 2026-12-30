#include "WorldPlacedNetActorTestSupport.h"

#include <Base/InitializerList.h>

// 놓인 Actor와 component의 판 번호와 구성 값의 시험이다(Docs/Design/GameNetworking 6.58절).
namespace rocks::world_placed_revision_tests_file {

using namespace world_placed_net_actor_test;

namespace {

struct RevisionWatch {
    // 지난번 뒤에 바뀌었는지다.
    bool Changed() noexcept {
        const uint64 before = last;
        last = world.PlacedRevision();
        CHECK(last >= before);
        return last != before;
    }

    World& world;
    uint64 last = 0;
};

UniquePtr<World> MakeKeeping(RosterScene& scene, bool authority) noexcept {
    UniquePtr<World> world = scene.MakeWorld(authority);
    if (world) {
        world->SetKeepsPlacedNetActors(true);
        CHECK(world->BeginPlay());
    }

    return world;
}

} // namespace

TEST(PlacedNetActors_TheRevisionCountsEveryChange) {
    for (const bool authority : {true, false}) {
        RosterScene scene;
        REQUIRE(scene.ready);
        UniquePtr<World> owned = MakeKeeping(scene, authority);
        REQUIRE(owned);
        World& world = *owned;
        RevisionWatch watch{world};
        CHECK((watch.Changed() && !watch.Changed()));
        const auto level = scene.Adopt(world);
        REQUIRE(level);
        CHECK(watch.Changed());
        REQUIRE(world.NotifyLevelAdoptionFinished(level.Value()));
        CHECK(watch.Changed());
        REQUIRE((world.Tick(RosterStep) && world.Tick(RosterStep)));
        (void)watch.Changed();

        // 놓이지 않은 것과 아무 일 없는 프레임은 세지 않는다.
        auto spawned = world.SpawnActor<PlacedActor>();
        REQUIRE(spawned);
        const ObjectHandle local = scene.Find(world, MemberLocal);
        auto added = world.AddComponent<SceneComponent>(local);
        REQUIRE((added && world.DestroyComponent(added.Value())));
        REQUIRE((world.DestroyActor(spawned.Value()) && world.Tick(RosterStep)));
        REQUIRE(world.Tick(RosterStep));
        CHECK(!watch.Changed());

        REQUIRE(world.DestroyComponent(PartsOf(world, local).arm));
        CHECK(watch.Changed());
        REQUIRE(world.DestroyActor(local));
        CHECK(watch.Changed());
        if (authority) {
            REQUIRE(world.With<Actor>(scene.Find(world, MemberPlain), [](Actor& actor) noexcept {
                return actor.StopReplication(false);
            }));
            CHECK(watch.Changed());
        }

        REQUIRE(world.DestroyLevel(level.Value()));
        CHECK(watch.Changed());
        REQUIRE(world.Settle());
        CHECK(world.Shutdown());
    }
}

// 실행 중에 prefab으로 만든 것도 배치 번호를 갖지만 저장된 이름으로 가리킬 수 없다. 발사체가 생기고
// 없어질 때마다 이름표를 다시 묻게 하지 않는다.
TEST(PlacedNetActors_SpawnedPrefabsDoNotCount) {
    for (const bool authority : {true, false}) {
        RosterScene scene;
        REQUIRE(scene.ready);
        UniquePtr<World> owned = MakeKeeping(scene, authority);
        REQUIRE(owned);
        World& world = *owned;
        REQUIRE(!scene.Open(world).IsNull());
        REQUIRE((world.Tick(RosterStep) && world.Tick(RosterStep)));
        RevisionWatch watch{world};
        CHECK((watch.Changed() && !watch.Changed()));
        RosterExpander spawner{.allocator = scene.allocator, .fromLevel = false};
        REQUIRE(spawner.Adopt(world, world.PersistentLevel(), 0));
        const ObjectHandle spawned = world.FindActorByEntityId(Guid{0x4558504eull, 1});
        REQUIRE(!spawned.IsNull());
        const PlacedParts parts = PartsOf(world, spawned);
        CHECK((world.GetPlacedIndex(parts.arm) != 0 && world.GetPlacedLayout(parts.arm) == 0));
        REQUIRE((world.DestroyComponent(parts.mount) && world.Tick(RosterStep)));
        REQUIRE((world.DestroyActor(spawned) && world.Tick(RosterStep) && world.Tick(RosterStep)));
        CHECK(!watch.Changed());
        CHECK(world.Shutdown());
    }
}

// 명단을 적지 않는 World에는 구성 값도 없다.
TEST(PlacedNetActors_LayoutsAreTheSameOnBothSides) {
    RosterScene scene;
    REQUIRE(scene.ready);
    UniquePtr<World> server = MakeKeeping(scene, true);
    UniquePtr<World> client = MakeKeeping(scene, false);
    UniquePtr<World> plain = scene.MakeWorld(true);
    REQUIRE((server && client && plain));
    REQUIRE(!scene.Open(*server).IsNull());
    REQUIRE(!scene.Open(*client).IsNull());
    REQUIRE(!scene.Open(*plain).IsNull());
    for (const RosterMember member : {MemberPlain, MemberFlagged, MemberLocal}) {
        const PlacedParts there = PartsOf(*server, scene.Find(*server, member));
        const PlacedParts here = PartsOf(*client, scene.Find(*client, member));
        const uint32 base = server->GetPlacedLayout(there.base);
        const uint32 arm = server->GetPlacedLayout(there.arm);
        const uint32 mount = server->GetPlacedLayout(there.mount);
        CHECK((base != 0 && arm != 0 && mount != 0));
        CHECK((base != arm && arm != mount && base != mount));
        CHECK((client->GetPlacedLayout(here.base) == base &&
               client->GetPlacedLayout(here.arm) == arm &&
               client->GetPlacedLayout(here.mount) == mount));
        CHECK(plain->GetPlacedLayout(PartsOf(*plain, scene.Find(*plain, member)).arm) == 0);
    }

    // 저장된 것이 아니면 없다.
    const ObjectHandle local = scene.Find(*server, MemberLocal);
    auto added = server->AddComponent<SceneComponent>(local);
    REQUIRE(added);
    CHECK((server->GetPlacedLayout(added.Value()) == 0 && server->GetPlacedLayout(local) == 0));
    CHECK(server->GetPlacedLayout(ObjectHandle{}) == 0);
    CHECK((server->Shutdown() && client->Shutdown() && plain->Shutdown()));
}

} // namespace rocks::world_placed_revision_tests_file
