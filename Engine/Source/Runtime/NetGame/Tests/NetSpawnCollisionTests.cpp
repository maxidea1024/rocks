#include "NetPrefabTestSupport.h"

#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>

// 받은 Actor는 이쪽의 것이 막고 있어도 서버가 정한 자리에 만든다(Docs/Design/PhysicsModule 5.7절).
namespace rocks::net::test::net_spawn_collision_tests_file {

using world_fixture::SpawnCollisionCrate;

namespace {

constexpr Guid CratePrefab{0x4e535043ull, 1};

Span<const WorldSubsystemType> PhysicsTypes() noexcept {
    static const WorldSubsystemType types[] = {PhysicsWorldSubsystem::Type()};
    return Span<const WorldSubsystemType>(types);
}

const Vec3d Place(300.0, 0.0, 0.0);

// 이쪽에만 있는 상자로 막는다.
bool Block(World& world) noexcept {
    return world
        .SpawnActor<SpawnCollisionCrate>(
            SpawnParams::At(Transform(Quatd::Identity(), Place, Vec3d::One())))
        .IsOk();
}

void CheckArrives(PlacementLink& link, ObjectHandle crate) noexcept {
    link.Settle();
    const ObjectHandle mine = link.Remote(crate);
    REQUIRE(link.client.IsLive(mine));
    const auto location = link.Client().With<SceneComponent>(
        RootOf(link.Client(), mine),
        [](const SceneComponent& root) noexcept { return root.WorldLocation(); });
    CHECK(location && (location.Value() - Place).Length() < 0.1);
    CHECK(link.error == ErrorCode::None);
}

} // namespace

TEST(NetSpawnCollision_ReceivedActorsKeepThePlace) {
    PlacementLink link(true, PhysicsTypes());
    REQUIRE(Block(link.Client()));
    const ObjectHandle crate =
        link.server.SpawnDeferred(ObjectTypeIdOf<SpawnCollisionCrate>(), true);
    REQUIRE(
        link.Server().SetSpawnTransform(crate, Transform(Quatd::Identity(), Place, Vec3d::One())));
    REQUIRE(link.Server().FinishSpawning(crate));
    CheckArrives(link, crate);
}

TEST(NetSpawnCollision_ReceivedPrefabsKeepThePlace) {
    PrefabLink link(true, {}, PhysicsTypes());
    const ObjectHandle author = link.Author<SpawnCollisionCrate>();
    link.Publish(CratePrefab, Span<const ObjectHandle>(&author, 1));
    REQUIRE(Block(link.Client()));
    SpawnPrefabParams params;
    params.transform.translation = Place;
    CheckArrives(link, link.SpawnOne(CratePrefab, params));
}

} // namespace rocks::net::test::net_spawn_collision_tests_file
