#include "WorldSaveTestSupport.h"

#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.h>

// 레벨 Actor의 파괴와 루트 위치가 남는지 본다(Docs/Design/SaveGame.ko.md 7.1절 SV-D29·D30).
namespace rocks::world_save_actor_tests_file {

using namespace world_save_test;
using world_fixture::PrefabHookActor;

namespace {

constexpr Vec3d LevelPlace(100.0, 0.0, 0.0);
constexpr Vec3d MovedPlace(250.0, -40.0, 12.5);

bool AuthorPlaced(SaveScene& scene, LevelBodyEncodeResult& body, const Vec3d& at = LevelPlace,
                  ComponentMobility mobility = ComponentMobility::Movable) noexcept {
    return scene.Author(body, [&](World& world, ObjectHandle level) noexcept {
        const ObjectHandle root =
            AddBatteryRoot(world, SpawnCrate(world, level, FirstEntity), 1, at);
        return world
            .With<SceneComponent>(
                root, [mobility](SceneComponent& scene) noexcept { scene.SetMobility(mobility); })
            .IsOk();
    });
}

// OnAwake가 불린 수를 센다.
struct AwakeCounter {
    AwakeCounter() noexcept {
        PrefabHookActor::SetAwakeHook(
            [](PrefabHookActor&, void* user) noexcept {
                ++static_cast<AwakeCounter*>(user)->count;
            },
            this);
    }

    ~AwakeCounter() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    }

    uint32 count = 0;
};

} // namespace

// 게임이 파괴한 Actor는 깨어나지 않고 사라진다. 저장 필드가 없어도 된다.
TEST(WorldSave_DestroyedActorStaysDestroyed) {
    SaveScene scene(20);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<PrefabHookActor>(world, level, FirstEntity).IsNull() &&
               !SpawnCrate(world, level, SecondEntity).IsNull();
    }));
    AwakeCounter awake;
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull());
    CHECK(awake.count == 1);
    REQUIRE(scene.world->DestroyActor(scene.Find(FirstEntity)) && scene.Frame());
    CHECK(scene.save->IsActorRemoved(FirstEntity) && !scene.save->IsActorRemoved(SecondEntity));

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Unload(level));
        level = scene.Load(body);
        REQUIRE(!level.IsNull() && scene.Frame());
        CHECK(awake.count == 1);
        CHECK(scene.Find(FirstEntity).IsNull() && !scene.Find(SecondEntity).IsNull());
        CHECK(scene.save->IsActorRemoved(FirstEntity) && !scene.save->IsActorRemoved(SecondEntity));
    }
}

// 깨어나면서 스스로 파괴한 것도 게임이 지운 것이다. 다음에는 깨어나지 않는다.
TEST(WorldSave_ActorMayDestroyItselfWhileAwakening) {
    SaveScene scene(27);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<PrefabHookActor>(world, level, FirstEntity).IsNull();
    }));
    uint32 awake = 0;
    PrefabHookActor::SetAwakeHook(
        [](PrefabHookActor& actor, void* user) noexcept {
            ++*static_cast<uint32*>(user);
            CHECK(actor.GetWorld().DestroyActor(actor.Handle()));
        },
        &awake);
    ObjectHandle level = scene.Load(body);
    const bool reloaded = !level.IsNull() && scene.Frame() && scene.Unload(level) &&
                          !scene.Load(body).IsNull() && scene.Frame();
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(reloaded);
    CHECK(awake == 1);
    CHECK(scene.save->IsActorRemoved(FirstEntity) && scene.Find(FirstEntity).IsNull());
}

// 파괴하면 담아 둔 값도 지운다.
TEST(WorldSave_DestroyDropsSavedValues) {
    SaveScene scene(21);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorPlaced(scene, body));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 1);
    level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.world->DestroyActor(scene.Find(FirstEntity)) && scene.Frame());
    CHECK(scene.save->SavedActorCount() == 0);
    REQUIRE(scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 0 && scene.save->IsActorRemoved(FirstEntity));
}

// 파괴된 부모에 붙어 있던 Actor는 살아서 돌아온다.
TEST(WorldSave_RemovedParentLeavesItsChild) {
    SaveScene scene(22);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        const ObjectHandle parent =
            AddBatteryRoot(world, SpawnCrate(world, level, FirstEntity), 1, LevelPlace);
        const ObjectHandle child =
            AddBatteryRoot(world, SpawnCrate(world, level, SecondEntity), 2, Vec3d(5.0, 0.0, 0.0));
        return world
            .With<SceneComponent>(
                child, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); })
            .IsOk();
    }));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.world->DestroyActor(scene.Find(FirstEntity)) &&
            scene.Frame() && scene.Unload(level));
    level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.Frame());
    CHECK(scene.Find(FirstEntity).IsNull());
    CHECK(scene.Coins(SecondEntity) == LevelCoins);
    auto parent = scene.world->With<SceneComponent>(
        RootOf(*scene.world, scene.Find(SecondEntity)),
        [](SceneComponent& value) noexcept { return value.Parent(); });
    CHECK(parent && parent.Value().IsNull());
}

// 움직인 루트는 그 자리로 돌아오고, 움직이지 않은 루트는 고친 레벨의 자리를 따른다.
TEST(WorldSave_RootPositionRestores) {
    SaveScene scene(23);
    REQUIRE(scene.ready && scene.save != nullptr);
    const Vec3d revisedPlace(-30.0, 0.0, 0.0);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult revised(scene.allocator);
    REQUIRE(AuthorPlaced(scene, body) && AuthorPlaced(scene, revised, revisedPlace));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 0);
    level = scene.Load(revised);
    REQUIRE(!level.IsNull());
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == revisedPlace);

    REQUIRE(MoveRoot(*scene.world, scene.Find(FirstEntity), MovedPlace));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Unload(level));
        CHECK(scene.save->SavedActorCount() == 1);
        level = scene.Load(body);
        REQUIRE(!level.IsNull());
        CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == MovedPlace);
        CHECK(scene.Coins(FirstEntity) == LevelCoins);
    }
}

// 옮겨 놓은 레벨 인스턴스의 Actor도 World 자리로 돌아온다.
TEST(WorldSave_RootPositionIsInWorldSpace) {
    SaveScene scene(24);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorPlaced(scene, body));
    const auto load = [&]() noexcept {
        LevelAdoptOptions options;
        options.levelTransform.translation = Vec3d(1000.0, 0.0, 0.0);
        return scene.Load(body, Move(options));
    };
    const ObjectHandle level = load();
    REQUIRE(!level.IsNull());
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == Vec3d(1100.0, 0.0, 0.0));
    REQUIRE(MoveRoot(*scene.world, scene.Find(FirstEntity), MovedPlace) && scene.Unload(level));
    REQUIRE(!load().IsNull());
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == MovedPlace);
}

// 게임 중에 다른 Actor에 붙은 루트는 위치를 담지 않고 한 번 경고한다. 값은 담는다.
TEST(WorldSave_AttachedRootKeepsTheLevelPlace) {
    SaveScene scene(25);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorPlaced(scene, body));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull());
    const ObjectHandle carrier = SpawnCrate(*scene.world, level, SecondEntity);
    const ObjectHandle carrierRoot = AddBatteryRoot(*scene.world, carrier, 1, MovedPlace);
    REQUIRE(!carrierRoot.IsNull());
    REQUIRE(scene.world->With<SceneComponent>(
        RootOf(*scene.world, scene.Find(FirstEntity)),
        [&](SceneComponent& value) noexcept { return value.AttachTo(carrierRoot); }));
    REQUIRE(scene.SetCoins(FirstEntity, ChangedCoins));
    LogProbe log("was attached, detached or removed");
    REQUIRE(log.started && scene.Unload(level));
    CHECK(log.Count() == 1);
    level = scene.Load(body);
    REQUIRE(!level.IsNull());
    CHECK(scene.Coins(FirstEntity) == ChangedCoins);
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == LevelPlace);
}

// 담은 뒤에 레벨의 루트가 Static이 되면 경고하고 레벨의 자리를 쓴다. 담은 자리는 잃지 않는다.
TEST(WorldSave_StaticRootIgnoresTheSavedPlace) {
    SaveScene scene(26);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult fixed(scene.allocator);
    REQUIRE(AuthorPlaced(scene, body) &&
            AuthorPlaced(scene, fixed, LevelPlace, ComponentMobility::Static));
    const ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && MoveRoot(*scene.world, scene.Find(FirstEntity), MovedPlace) &&
            scene.Unload(level));
    LogProbe log("has a saved position");
    const ObjectHandle still = scene.Load(fixed);
    REQUIRE(log.started && !still.IsNull());
    CHECK(log.Count() == 1);
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == LevelPlace);
    REQUIRE(scene.Unload(still) && !scene.Load(body).IsNull());
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == MovedPlace);
}

} // namespace rocks::world_save_actor_tests_file
