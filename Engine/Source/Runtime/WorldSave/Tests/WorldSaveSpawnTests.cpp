#include "WorldSaveTestSupport.h"

// 게임이 만든 Actor가 레벨과 함께 사라졌다가 돌아오는지 본다(Docs/Design/SaveGame.ko.md 7.1절
// SV-D30). prefab 인스턴스는 PrefabStreaming_SpawnedPrefabReturnsWithItsCell이 본다.
namespace rocks::world_save_spawn_tests_file {

using namespace world_save_test;

namespace {

constexpr int32 ChangedCharge = 7;

LevelAdoptOptions AssetLevel() noexcept {
    LevelAdoptOptions options;
    options.levelAsset = MapAsset;
    return options;
}

bool AuthorEmpty(SaveScene& scene, LevelBodyEncodeResult& body) noexcept {
    return scene.Author(body, [](World&, ObjectHandle) noexcept { return true; });
}

// 범위를 벗어나면 hook을 되돌린다.
struct AwakeHookScope {
    AwakeHookScope(WorldSaveDrop::AwakeHook hook, void* user) noexcept {
        WorldSaveDrop::SetAwakeHook(hook, user);
    }

    ~AwakeHookScope() {
        WorldSaveDrop::SetAwakeHook(nullptr, nullptr);
    }
};

} // namespace

// 값, Component의 값, 위치, 표시가 OnAwake 전에 돌아온다. 루트의 클래스 기본 자리가 위치에 두 번
// 더해지지 않는다. 다시 내렸다 올려도 같고, 게임이 파괴하면 돌아오지 않는다.
TEST(WorldSave_SpawnedActorReturnsWithItsLevel) {
    SaveScene scene(40);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    World& world = *scene.world;
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    const ObjectHandle drop =
        SpawnDrop(world, level, DropEntity, ChangedCoins, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!drop.IsNull());
    const Vec3d placed(100.0 + WorldSaveDrop::DefaultRootX, 0.0, 0.0);
    CHECK(RootLocation(world, drop) == placed);
    CHECK(world.With<WorldSaveBattery>(RootOf(world, drop), [](WorldSaveBattery& value) noexcept {
        value.charge = ChangedCharge;
    }));

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Unload(level));
        CHECK(scene.Find(DropEntity).IsNull());
        CHECK(scene.save->SavedSpawnCount() == 1);
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        CHECK(scene.save->SavedSpawnCount() == 0);
        const DropView view = ReadDrop(world, DropEntity);
        CHECK(view.coins == ChangedCoins && view.coinsAtAwake == ChangedCoins);
        CHECK(view.charge == ChangedCharge && view.saves);
        CHECK(RootLocation(world, scene.Find(DropEntity)) == placed);
        CHECK(world.GetActorLevel(scene.Find(DropEntity)).Value() == level);
    }

    REQUIRE(world.DestroyActor(scene.Find(DropEntity)) && scene.Frame());
    REQUIRE(scene.Unload(level));
    CHECK(scene.save->SavedSpawnCount() == 0 && !scene.save->IsActorRemoved(DropEntity));
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(scene.Find(DropEntity).IsNull());
}

// 영구 레벨에 만든 것은 다른 레벨이 내려가도 그대로 있다.
TEST(WorldSave_PersistentSpawnIgnoresOtherLevels) {
    SaveScene scene(41);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    const ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    const ObjectHandle drop = SpawnDrop(*scene.world, {}, DropEntity, ChangedCoins);
    REQUIRE(!drop.IsNull() && scene.Unload(level));
    CHECK(scene.save->SavedSpawnCount() == 0 && scene.Find(DropEntity) == drop);
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(scene.Find(DropEntity) == drop);
}

// 다시 찾을 수 없는 레벨이면 담지 않고 한 번 알린다.
TEST(WorldSave_SpawnInUnnamedLevelWarns) {
    SaveScene scene(42);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    const ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && !SpawnDrop(*scene.world, level, DropEntity, 1).IsNull());
    LogProbe log("its level is not an asset");
    REQUIRE(log.started && scene.Unload(level));
    CHECK(log.Count() == 1);
    CHECK(scene.save->SavedSpawnCount() == 0);
}

// 만들지 못한 것은 버리지 않는다. 다음에 레벨이 올라올 때 다시 해 본다.
TEST(WorldSave_FailedRespawnIsTriedAgain) {
    SaveScene scene(43);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(!SpawnDrop(*scene.world, level, DropEntity, ChangedCoins).IsNull());
    REQUIRE(scene.Unload(level));
    {
        const AwakeHookScope hook(
            [](WorldSaveDrop&, void*) noexcept {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            },
            nullptr);
        LogProbe log("could not be spawned again", LogLevel::Error);
        REQUIRE(log.started);
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
        CHECK(log.Count() == 1);
    }

    CHECK(scene.save->SavedSpawnCount() == 1);
    REQUIRE(scene.Frame() && scene.Unload(level));
    CHECK(scene.save->SavedSpawnCount() == 1);
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(ReadDrop(*scene.world, DropEntity).coins == ChangedCoins);
}

// 되살아나다가 레벨을 내리고 실패하면 그때 담긴 새 상태 하나만 남는다.
TEST(WorldSave_FailedRespawnKeepsTheNewerState) {
    SaveScene scene(47);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(!SpawnDrop(*scene.world, level, DropEntity, 1).IsNull() && scene.Unload(level));
    {
        const AwakeHookScope hook(
            [](WorldSaveDrop& drop, void*) noexcept {
                drop.coins = ChangedCoins;
                CHECK(drop.GetWorld().DestroyLevel(drop.GetLevel()));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            },
            nullptr);
        (void)scene.Load(body, AssetLevel());
    }

    REQUIRE(scene.Frame());
    CHECK(scene.save->SavedSpawnCount() == 1);
    REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    CHECK(ReadDrop(*scene.world, DropEntity).coins == ChangedCoins);
}

// 되살아나면서 스스로 파괴한 것은 끝난 것이다.
TEST(WorldSave_RespawnMayDestroyItself) {
    SaveScene scene(44);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(!SpawnDrop(*scene.world, level, DropEntity, 1).IsNull() && scene.Unload(level));
    {
        const AwakeHookScope hook(
            [](WorldSaveDrop& drop, void*) noexcept {
                return drop.GetWorld().DestroyActor(drop.Handle());
            },
            nullptr);
        level = scene.Load(body, AssetLevel());
        REQUIRE(!level.IsNull());
    }

    REQUIRE(scene.Frame());
    CHECK(scene.Find(DropEntity).IsNull() && scene.save->SavedSpawnCount() == 0);
    REQUIRE(scene.Unload(level) && !scene.Load(body, AssetLevel()).IsNull());
    CHECK(scene.Find(DropEntity).IsNull());
}

// 게임이 같은 Entity ID로 이미 만들었으면 그것을 둔다.
TEST(WorldSave_RespawnKeepsAnExistingActor) {
    SaveScene scene(45);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    const ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(!SpawnDrop(*scene.world, level, DropEntity, ChangedCoins).IsNull());
    REQUIRE(scene.Unload(level));
    const ObjectHandle other = SpawnDrop(*scene.world, {}, DropEntity, 1);
    REQUIRE(!other.IsNull());
    LogProbe log("is already in the world");
    REQUIRE(log.started && !scene.Load(body, AssetLevel()).IsNull());
    CHECK(log.Count() == 1);
    CHECK(scene.Find(DropEntity) == other && scene.save->SavedSpawnCount() == 0);
    CHECK(ReadDrop(*scene.world, DropEntity).coins == 1);
}

// 되살리는 hook이 만든 다른 Actor에는 저장된 값을 쓰지 않는다.
TEST(WorldSave_RespawnHookSpawnsAreUntouched) {
    SaveScene scene(46);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorEmpty(scene, body));
    const ObjectHandle level = scene.Load(body, AssetLevel());
    REQUIRE(!level.IsNull());
    REQUIRE(!SpawnDrop(*scene.world, level, DropEntity, ChangedCoins).IsNull());
    REQUIRE(scene.Unload(level));
    {
        const AwakeHookScope hook(
            [](WorldSaveDrop& drop, void*) noexcept {
                SpawnParams params;
                params.entityGuid = SecondEntity;
                auto crate = drop.GetWorld().SpawnActor<WorldSaveCrate>(params);
                return crate ? Result<void>::Success() : Result<void>::Failure(crate.Error());
            },
            nullptr);
        REQUIRE(!scene.Load(body, AssetLevel()).IsNull());
    }

    CHECK(ReadDrop(*scene.world, DropEntity).coins == ChangedCoins);
    CHECK(scene.Coins(SecondEntity) == 0);
    CHECK(scene.world->With<Actor>(scene.Find(SecondEntity),
                                   [](Actor& actor) noexcept { CHECK(!actor.SavesWithWorld()); }));
}

} // namespace rocks::world_save_spawn_tests_file
