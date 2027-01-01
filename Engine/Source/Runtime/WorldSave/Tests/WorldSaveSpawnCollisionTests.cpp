#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>

// 레벨이 준 Actor와 저장에서 되살린 Actor는 막혀 있어도 있던 자리에 선다(Docs/Design/PhysicsModule
// 5.7절).
namespace rocks::world_save_spawn_collision_tests_file {

using namespace world_save_test;
using world_fixture::SpawnCollisionCrate;

namespace {

const Vec3d Place(300.0, 0.0, 0.0);

ObjectHandle SpawnAtPlace(World& world, ObjectHandle level, const Guid& entity) noexcept {
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), Place, Vec3d::One()), level);
    params.entityGuid = entity;
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    auto crate = world.SpawnActor<SpawnCollisionCrate>(params);
    return crate ? crate.Value() : ObjectHandle{};
}

} // namespace

TEST(WorldSave_BlockedActorsReturnToTheirPlace) {
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    SaveScene scene(60, WorldKind::Game, true, &physics);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    // 겹쳐 놓은 상자 둘이다.
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAtPlace(world, level, FirstEntity).IsNull() &&
               !SpawnAtPlace(world, level, SecondEntity).IsNull();
    }));
    LevelAdoptOptions options;
    options.levelAsset = MapAsset;
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, Move(options));
    REQUIRE(!level.IsNull());
    CHECK(RootLocation(world, scene.Find(FirstEntity)) == Place);
    CHECK(RootLocation(world, scene.Find(SecondEntity)) == Place);

    // 게임이 같은 자리에 하나 더 만들고, 레벨과 함께 내렸다 올린다.
    const ObjectHandle drop = SpawnAtPlace(world, level, DropEntity);
    REQUIRE(!drop.IsNull());
    REQUIRE(scene.Edit<Actor>(DropEntity,
                              [](Actor& actor) noexcept { actor.SetSavesWithWorld(true); }));
    REQUIRE(scene.Unload(level));
    CHECK(scene.save->SavedSpawnCount() == 1);
    LevelAdoptOptions again;
    again.levelAsset = MapAsset;
    level = scene.Load(body, Move(again));
    REQUIRE(!level.IsNull());
    CHECK(scene.save->SavedSpawnCount() == 0);
    for (const Guid& entity : {FirstEntity, SecondEntity, DropEntity}) {
        REQUIRE(!scene.Find(entity).IsNull());
        CHECK(RootLocation(world, scene.Find(entity)) == Place);
    }
}

} // namespace rocks::world_save_spawn_collision_tests_file
