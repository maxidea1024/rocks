#include "PrefabStreamingGameTestScene.h"

#include <WorldSave/Private/SavedWorldFormat.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <WorldTestFixtures/WorldSaveChildFixture.generated.h>
#include <WorldTestFixtures/WorldSaveFixture.generated.h>
#include <WorldTestFixtures/WorldSaveFixture.h>

// prefab 배치가 든 셀을 내리고 다시 읽는 시험이다(Docs/Design/WorldStreaming 4.4.3절·5.5절 WS5):
// 옛 셀 Level이 파괴를 기다리는 동안 같은 셀을 다시 바라도 펼친 Actor의 Entity ID와 배치 열쇠가
// 겹치지 않는다. 셀이 다시 올라오면 게임이 바꾼 값·위치·파괴가 남아 있다(Docs/Design/SaveGame.ko.md
// 7절 SV5a).
namespace rocks::prefab_streaming_runtime_tests_file {

using namespace prefab_streaming_game_test;
using world_fixture::SpawnCollisionCrate;
using world_fixture::WorldSaveDrop;
using world_fixture::WorldSaveGun;
using world_fixture::WorldSaveMounted;
using world_fixture::WorldSaveTank;

namespace {

// 기본 격자에서 두 배치가 서로의 로드 범위 밖인 자리(cm)다.
constexpr double DistantX = 1000000.0;
// 게임이 만드는 인스턴스의 Guid다.
constexpr Guid SpawnedInstance{0x535057ull, 1};

// 배치 둘이 있는 스트리밍 레벨을 저장한다.
bool SavePlacedCells(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto close = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto distant = side.Place(SecondInstance, At(DistantX, 0.0, 0.0));
    auto enabled = side.world->With<WorldSettings>(
        side.world->LevelWorldSettings(side.level),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; });
    return close && distant && enabled && side.Save().IsOk();
}

// prefab 원형을 World와 함께 저장하는 물건(coins가 1)으로 바꾼다. 루트는 클래스가 선언한 것이다.
bool AuthorDropPrefab(PlacementScene& scene) noexcept {
    World& world = *scene.author;
    auto level = world.GetActorLevel(scene.authored);
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto drop = world.SpawnActor<WorldSaveDrop>(params);
    if (!drop || !world.With<WorldSaveDrop>(drop.Value(), [](WorldSaveDrop& value) noexcept {
            value.coins = 1;
            value.SetSavesWithWorld(true);
        })) {
        return false;
    }

    scene.authored = drop.Value();
    return scene.SaveAuthored();
}

// prefab 원형을 총을 자식으로 둔 탱크로 바꾼다. withDrop이면 탱크 아래에 물건 하나를 더 둔다.
bool AuthorTankPrefab(PlacementScene& scene, bool withDrop) noexcept {
    World& world = *scene.author;
    auto level = world.GetActorLevel(scene.authored);
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto tank = world.SpawnActor<WorldSaveTank>(params);
    if (!tank || !world.With<Actor>(tank.Value(),
                                    [](Actor& value) noexcept { value.SetSavesWithWorld(true); })) {
        return false;
    }

    const ObjectHandle mount = RootOf(world, tank.Value());
    if (!world.With<ChildActorComponent>(mount, [](ChildActorComponent& value) noexcept {
            return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<WorldSaveGun>()));
        })) {
        return false;
    }

    if (withDrop) {
        auto drop = world.SpawnActor<WorldSaveDrop>(params);
        if (!drop || !world.With<SceneComponent>(
                         RootOf(world, drop.Value()),
                         [mount](SceneComponent& root) noexcept { return root.AttachTo(mount); })) {
            return false;
        }
    }

    scene.authored = tank.Value();
    return scene.SaveAuthored();
}

ObjectHandle GunOf(World& world, ObjectHandle tank) noexcept {
    return world.ChildActorOf(RootOf(world, tank));
}

bool SetCoins(World& world, ObjectHandle actor, int32 coins) noexcept {
    return world
        .With<WorldSaveMounted>(actor,
                                [coins](WorldSaveMounted& value) noexcept { value.coins = coins; })
        .IsOk();
}

int32 CoinsOf(World& world, ObjectHandle actor) noexcept {
    auto coins = world.With<WorldSaveMounted>(
        actor, [](WorldSaveMounted& value) noexcept { return value.coins; });
    return coins ? coins.Value() : -1;
}

// prefab 원형을 World와 함께 저장하고, 자리가 막히면 만들지 않는 상자로 바꾼다.
bool AuthorCratePrefab(PlacementScene& scene) noexcept {
    World& world = *scene.author;
    auto level = world.GetActorLevel(scene.authored);
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto crate = world.SpawnActor<SpawnCollisionCrate>(params);
    if (!crate || !world.With<Actor>(crate.Value(), [](Actor& value) noexcept {
            value.SetSavesWithWorld(true);
            value.SetSpawnCollision(SpawnCollisionMethod::FailIfBlocked);
        })) {
        return false;
    }

    scene.authored = crate.Value();
    return scene.SaveAuthored();
}

// 저장된 물건이 볼 값과 자리다.
bool HasSavedDrop(World& world, const Guid& entity, const Vec3d& at) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    auto kept = world.With<WorldSaveDrop>(actor, [](WorldSaveDrop& drop) noexcept {
        return drop.coins == 9 && drop.coinsAtAwake == 9 && drop.SavesWithWorld();
    });
    auto placed =
        world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& root) noexcept {
            auto transform = root.TryWorldTransform();
            return transform && transform.Value().translation == at;
        });
    return kept && kept.Value() && placed && placed.Value();
}

// 물건의 coins를 9로 하고 at으로 옮긴다.
bool ChangeDrop(World& world, ObjectHandle actor, const Vec3d& at) noexcept {
    return world.With<WorldSaveDrop>(actor, [](WorldSaveDrop& drop) noexcept { drop.coins = 9; }) &&
           world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& root) noexcept {
               return root.SetWorldLocationAndRotation(at, Quatd::Identity());
           });
}

// 리플렉션 없이 World 상태만 담는 저장 객체다.
struct PlainSave final : SaveData {
    using SaveData::SaveData;
};

// World를 담았을 때 게임이 만든 것의 기록 수다. 담지 못하면 -1이다.
int32 CountCapturedSpawns(StreamedPrefabGame& game) noexcept {
    Allocator& allocator = game.scene.env.allocator;
    PlainSave save(allocator);
    Array<Guid> maps(allocator);
    Array<uint8> bytes(allocator);
    if (!game.save->Capture(*game.world, save) || !save.ListWorldStates(maps) || maps.Size() != 1 ||
        !save.ReadWorldState(maps[0], bytes)) {
        return -1;
    }

    auto read = world_save::ReadSavedWorld(allocator, bytes.View());
    return read ? static_cast<int32>(read.Value().spawned.Size()) : -1;
}

} // namespace

TEST(PrefabStreaming_ReloadsPlacedCellWhileOldLevelLeaves) {
    PlacementScene scene("prefab-streaming-runtime");
    REQUIRE(scene.ready && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    CHECK(game.ExpandedOf(SecondInstance, Guid{}).IsNull());
    const ObjectHandle first = game.ExpandedOf(FirstInstance, Guid{});
    const Guid entity = game.world->GetEntityId(first);
    auto level = game.world->GetActorLevel(first);
    REQUIRE(level);

    // 파괴를 기다리는 동안 다시 바란다.
    REQUIRE(game.world->DestroyLevel(level.Value()));
    REQUIRE(game.RunUntil([&]() noexcept {
        const ObjectHandle again = game.ExpandedOf(FirstInstance, Guid{});
        return !again.IsNull() && again != first;
    }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance, Guid{})) == entity);
    CHECK(!game.world->HasLevel(level.Value()));
    CHECK(game.streaming->Stats().failedCells == 0);

    // 멀리 갔다가 돌아와도 같다.
    game.source.location = Vec3d(DistantX, 0.0, 0.0);
    REQUIRE(game.RunUntil(
        [&]() noexcept { return !game.ExpandedOf(SecondInstance, Guid{}).IsNull(); }));
    REQUIRE(
        game.RunUntil([&]() noexcept { return game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    game.source.location = Vec3d{};
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance, Guid{})) == entity);
    CHECK(game.streaming->Stats().failedCells == 0);
}

// 셀이 내려갔다 올라와도 배치가 펼친 Actor의 값과 위치가 남고, 게임이 파괴한 Actor는 돌아오지
// 않는다. 되돌린 루트는 배치의 앵커를 지킨다.
TEST(PrefabStreaming_ReloadedCellKeepsSavedState) {
    PlacementScene scene("prefab-streaming-save");
    REQUIRE(scene.ready && AuthorDropPrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    World& world = *game.world;
    const auto firstShown = [&]() noexcept {
        return !game.ExpandedOf(FirstInstance, Guid{}).IsNull();
    };
    const auto leaveAndReturn = [&](auto returned) noexcept {
        game.source.location = Vec3d(DistantX, 0.0, 0.0);
        if (!game.RunUntil([&]() noexcept {
                return !game.ExpandedOf(SecondInstance, Guid{}).IsNull() && !firstShown();
            })) {
            return false;
        }

        game.source.location = Vec3d{};
        return game.RunUntil(returned);
    };
    REQUIRE(game.RunUntil(firstShown));
    const Guid entity = world.GetEntityId(game.ExpandedOf(FirstInstance, Guid{}));
    const Vec3d moved(FirstX + 25.0, 3.0, 0.0);
    const auto moveRoot = [&](SceneComponent& root) noexcept -> Result<void> {
        return root.SetWorldLocationAndRotation(moved, Quatd::Identity());
    };
    CHECK(world.With<WorldSaveDrop>(game.ExpandedOf(FirstInstance, Guid{}),
                                    [](WorldSaveDrop& drop) noexcept {
                                        CHECK(drop.coins == 1);
                                        drop.coins = 9;
                                    }));
    REQUIRE(world.With<SceneComponent>(RootOf(world, game.ExpandedOf(FirstInstance, Guid{})),
                                       moveRoot));

    REQUIRE(leaveAndReturn(firstShown));
    const ObjectHandle again = game.ExpandedOf(FirstInstance, Guid{});
    CHECK(world.GetEntityId(again) == entity);
    CHECK(world.With<WorldSaveDrop>(again, [](WorldSaveDrop& drop) noexcept {
        CHECK(drop.coins == 9 && drop.coinsAtAwake == 9);
    }));
    CHECK(world.With<SceneComponent>(RootOf(world, again), [&](SceneComponent& root) noexcept {
        auto at = root.TryWorldTransform();
        CHECK(at && at.Value().translation == moved);
    }));
    CHECK(world.GetComponentAnchor(RootOf(world, again)));

    // 둘째 배치가 내려가면 첫 셀이 다시 올라온 것이다.
    REQUIRE(world.DestroyActor(again));
    REQUIRE(game.RunUntil([&]() noexcept { return world.FindActorByEntityId(entity).IsNull(); }));
    CHECK(game.save->IsActorRemoved(entity));
    const uint32 loaded = game.CellCount();
    REQUIRE(leaveAndReturn([&]() noexcept {
        return game.ExpandedOf(SecondInstance, Guid{}).IsNull() && game.CellCount() == loaded;
    }));
    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(game.streaming->Stats().failedCells == 0);
}

// 셀이 없는 동안 다른 Actor가 자리를 막아도 게임이 만든 prefab 인스턴스는 있던 자리로 돌아온다.
// 원형의 값은 막히면 만들지 않는 것이다(Docs/Design/PhysicsModule 5.7절).
TEST(PrefabStreaming_SpawnedPrefabReturnsToABlockedPlace) {
    PlacementScene scene("prefab-streaming-blocked");
    REQUIRE(scene.ready && AuthorCratePrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true, true);
    REQUIRE(game.ready);
    World& world = *game.world;
    const auto firstShown = [&]() noexcept {
        return !game.ExpandedOf(FirstInstance, Guid{}).IsNull();
    };
    REQUIRE(game.RunUntil(firstShown));
    auto cell = world.GetActorLevel(game.ExpandedOf(FirstInstance, Guid{}));
    REQUIRE(cell);
    const Vec3d place(FirstX, 300.0, 0.0);
    const ObjectHandle spawned = game.SpawnInto(cell.Value(), SpawnedInstance, place);
    REQUIRE(!spawned.IsNull());
    const Guid entity = world.GetEntityId(spawned);

    // 셀을 내리고, 늘 있는 레벨의 상자로 그 자리를 막는다.
    game.source.location = Vec3d(DistantX, 0.0, 0.0);
    REQUIRE(game.RunUntil([&]() noexcept {
        return !game.ExpandedOf(SecondInstance, Guid{}).IsNull() && !firstShown();
    }));
    REQUIRE(world.FindActorByEntityId(entity).IsNull());
    SpawnParams blocker = SpawnParams::At(At(place.x, place.y, place.z));
    blocker.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    REQUIRE(world.SpawnActor<SpawnCollisionCrate>(blocker));
    // 새로 만드는 것은 그 자리에 설 수 없다.
    SpawnParams refused = SpawnParams::At(At(place.x, place.y, place.z));
    refused.spawnCollision = SpawnCollisionMethod::FailIfBlocked;
    CHECK(!world.SpawnActor<SpawnCollisionCrate>(refused));

    game.source.location = Vec3d{};
    REQUIRE(game.RunUntil(firstShown));
    const ObjectHandle returned = world.FindActorByEntityId(entity);
    REQUIRE(!returned.IsNull());
    auto placed =
        world.With<SceneComponent>(RootOf(world, returned), [&](SceneComponent& root) noexcept {
            return root.WorldLocation() == place;
        });
    CHECK(placed && placed.Value());
    CHECK(game.save->SavedSpawnCount() == 0);
    CHECK(game.streaming->Stats().failedCells == 0);
}

// 게임이 셀에 만든 prefab 인스턴스는 셀과 함께 사라졌다가 같은 Entity ID로 돌아온다. 셀이 없는
// 동안에도 prefab은 상주한다. 게임이 파괴한 인스턴스는 돌아오지 않는다.
TEST(PrefabStreaming_SpawnedPrefabReturnsWithItsCell) {
    PlacementScene scene("prefab-streaming-spawn");
    REQUIRE(scene.ready && AuthorDropPrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    World& world = *game.world;
    const auto firstShown = [&]() noexcept {
        return !game.ExpandedOf(FirstInstance, Guid{}).IsNull();
    };
    const auto leaveAndReturn = [&]() noexcept {
        game.source.location = Vec3d(DistantX, 0.0, 0.0);
        if (!game.RunUntil([&]() noexcept {
                return !game.ExpandedOf(SecondInstance, Guid{}).IsNull() && !firstShown();
            })) {
            return false;
        }

        game.source.location = Vec3d{};
        return game.RunUntil(firstShown);
    };
    REQUIRE(game.RunUntil(firstShown));
    auto cell = world.GetActorLevel(game.ExpandedOf(FirstInstance, Guid{}));
    REQUIRE(cell);
    const ObjectHandle spawned =
        game.SpawnInto(cell.Value(), SpawnedInstance, Vec3d(50.0, 0.0, 0.0));
    REQUIRE(!spawned.IsNull());
    const Guid entity = world.GetEntityId(spawned);
    const Vec3d moved(60.0, 4.0, 0.0);
    REQUIRE(ChangeDrop(world, spawned, moved));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(leaveAndReturn());
        CHECK(HasSavedDrop(world, entity, moved));
        CHECK(game.save->SavedSpawnCount() == 0);
    }

    REQUIRE(world.DestroyActor(world.FindActorByEntityId(entity)));
    REQUIRE(game.RunUntil([&]() noexcept { return world.FindActorByEntityId(entity).IsNull(); }));
    REQUIRE(leaveAndReturn());
    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(game.streaming->Stats().failedCells == 0);
}

// prefab의 hook 안에서 World를 담아도 그 인스턴스가 담긴다.
TEST(PrefabStreaming_CaptureInsideASpawnHookKeepsTheInstance) {
    PlacementScene scene("prefab-streaming-hook");
    REQUIRE(scene.ready && AuthorDropPrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    // 셀이 올라와야 prefab도 상주한다.
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    struct HookCapture {
        PlainSave save;
        ErrorCode outcome = ErrorCode::NotReady;
    } captured{PlainSave(scene.env.allocator)};
    PlainSave& save = captured.save;
    WorldSaveDrop::SetAwakeHook(
        [](WorldSaveDrop& drop, void* user) noexcept {
            auto& capture = *static_cast<HookCapture*>(user);
            World& owner = drop.GetWorld();
            auto done = owner.GetSubsystem<WorldSaveSubsystem>()->Capture(owner, capture.save);
            capture.outcome = done ? ErrorCode::None : done.Error();
            return Result<void>::Success();
        },
        &captured);
    const ObjectHandle spawned =
        game.SpawnInto(game.world->PersistentLevel(), SpawnedInstance, Vec3d{});
    WorldSaveDrop::SetAwakeHook(nullptr, nullptr);
    REQUIRE(captured.outcome == ErrorCode::None);
    REQUIRE(!spawned.IsNull());
    Array<Guid> maps(scene.env.allocator);
    REQUIRE(save.ListWorldStates(maps) && maps.Size() == 1);
    Array<uint8> bytes(scene.env.allocator);
    REQUIRE(save.ReadWorldState(maps[0], bytes));
    auto read = world_save::ReadSavedWorld(scene.env.allocator, bytes.View());
    REQUIRE(read && read.Value().spawned.Size() == 1);
    const world_save::SavedSpawn& spawn = read.Value().spawned[0];
    CHECK(spawn.kind == world_save::SavedSpawnKind::Prefab && spawn.id == SpawnedInstance);
    CHECK(spawn.removed.IsEmpty() && spawn.actors.Contains(game.world->GetEntityId(spawned)));
}

// 저장한 뒤 새 World에서 맵을 열면 영구 레벨의 인스턴스는 바로, 셀의 인스턴스는 셀이 올라올 때
// 돌아온다.
TEST(PrefabStreaming_SpawnedPrefabRestoresIntoTheNextWorld) {
    PlacementScene scene("prefab-streaming-restore");
    REQUIRE(scene.ready && AuthorDropPrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    const auto firstShown = [&]() noexcept {
        return !game.ExpandedOf(FirstInstance, Guid{}).IsNull();
    };
    REQUIRE(game.RunUntil(firstShown));
    auto cell = game.world->GetActorLevel(game.ExpandedOf(FirstInstance, Guid{}));
    REQUIRE(cell);
    constexpr Guid persistentInstance{0x535057ull, 2};
    const ObjectHandle inCell = game.SpawnInto(cell.Value(), SpawnedInstance, Vec3d{});
    const ObjectHandle persistent =
        game.SpawnInto(game.world->PersistentLevel(), persistentInstance, Vec3d{});
    REQUIRE(!inCell.IsNull() && !persistent.IsNull());
    const Guid cellEntity = game.world->GetEntityId(inCell);
    const Guid persistentEntity = game.world->GetEntityId(persistent);
    const Vec3d cellAt(60.0, 4.0, 0.0);
    const Vec3d persistentAt(10.0, 1.0, 0.0);
    REQUIRE(ChangeDrop(*game.world, inCell, cellAt));
    REQUIRE(ChangeDrop(*game.world, persistent, persistentAt));
    // 클래스로 만든 것도 하나 둔다.
    auto single = game.world->SpawnActor<WorldSaveDrop>();
    REQUIRE(single && game.world->With<WorldSaveDrop>(single.Value(), [](WorldSaveDrop& value) {
        value.SetSavesWithWorld(true);
    }));
    const Guid singleEntity = game.world->GetEntityId(single.Value());
    const Vec3d singleAt(20.0, 2.0, 0.0);
    REQUIRE(ChangeDrop(*game.world, single.Value(), singleAt));
    PlainSave save(scene.env.allocator);
    REQUIRE(game.save->Capture(*game.world, save));

    // 엔진 없이 Subsystem만 세워 World에 보인다.
    Engine engine(scene.env.allocator);
    WorldSaveEngineSubsystem restores(scene.env.allocator);
    REQUIRE(restores.Initialize(engine));
    ErrorCode outcome = ErrorCode::NotReady;
    auto restored = WorldRestoreCallback::TryCreate(
        scene.env.allocator, [&outcome](Result<void> result) noexcept {
            outcome = result ? ErrorCode::None : result.Error();
        });
    REQUIRE(restored && restores.Restore(save, Move(restored.Value())));
    restores.OnFrameBegin(engine);
    REQUIRE(outcome == ErrorCode::None && restores.HasPendingState());
    game.outer.context = &restores;
    game.outer.find = [](const void* context, SubsystemKey key) noexcept -> void* {
        auto* subsystem = static_cast<WorldSaveEngineSubsystem*>(const_cast<void*>(context));
        return key == SubsystemKeyOf<WorldSaveEngineSubsystem>()
                   ? static_cast<EngineSubsystem*>(subsystem)
                   : nullptr;
    };
    REQUIRE(game.Restart());
    CHECK(!restores.HasPendingState());
    CHECK(HasSavedDrop(*game.world, persistentEntity, persistentAt));
    CHECK(HasSavedDrop(*game.world, singleEntity, singleAt));
    // 아직 올라오지 않은 셀의 것까지 모두 다시 담긴다.
    CHECK(CountCapturedSpawns(game) == 3);
    REQUIRE(game.RunUntil(firstShown));
    CHECK(HasSavedDrop(*game.world, cellEntity, cellAt));
    CHECK(game.save->SavedSpawnCount() == 0);
    CHECK(CountCapturedSpawns(game) == 3);
    restores.Deinitialize(engine);
}

// Play 전에 맵 코드가 만든 prefab은 담지 않는다. 맵을 열 때마다 다시 생기므로 담으면 둘이 된다.
TEST(PrefabStreaming_MapCodePrefabIsNotCaptured) {
    PlacementScene scene("prefab-streaming-map-code");
    REQUIRE(scene.ready && AuthorDropPrefab(scene) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {});
    REQUIRE(game.ready);
    // 셀이 올라와야 prefab도 상주한다.
    REQUIRE(
        game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance, Guid{}).IsNull(); }));
    const ObjectHandle persistent = game.world->PersistentLevel();
    REQUIRE(!game.SpawnInto(persistent, SpawnedInstance, Vec3d{}).IsNull());
    REQUIRE(game.world->BeginPlay());
    CHECK(CountCapturedSpawns(game) == 0);
    REQUIRE(!game.SpawnInto(persistent, Guid{0x535057ull, 3}, Vec3d{}).IsNull());
    CHECK(CountCapturedSpawns(game) == 1);
}

// 셀이 다시 올라오면 게임이 만든 prefab 인스턴스의 자식 Actor도 바뀐 값으로 돌아온다
// (Docs/Design/EngineRuntime 47.14절).
TEST(PrefabStreaming_SpawnedPrefabKeepsItsChildActor) {
    PlacementScene scene("prefab-streaming-child");
    REQUIRE(scene.ready && AuthorTankPrefab(scene, false) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    World& world = *game.world;
    const auto firstShown = [&]() noexcept {
        return !game.ExpandedOf(FirstInstance, Guid{}).IsNull();
    };
    REQUIRE(game.RunUntil(firstShown));
    auto cell = world.GetActorLevel(game.ExpandedOf(FirstInstance, Guid{}));
    REQUIRE(cell);
    const ObjectHandle spawned = game.SpawnInto(cell.Value(), SpawnedInstance, Vec3d{});
    REQUIRE(!spawned.IsNull());
    const Guid entity = world.GetEntityId(spawned);
    REQUIRE(SetCoins(world, GunOf(world, spawned), 9));
    REQUIRE(SetCoins(world, GunOf(world, game.ExpandedOf(FirstInstance, Guid{})), 8));
    game.source.location = Vec3d(DistantX, 0.0, 0.0);
    REQUIRE(game.RunUntil([&]() noexcept {
        return !game.ExpandedOf(SecondInstance, Guid{}).IsNull() && !firstShown();
    }));
    game.source.location = Vec3d{};
    REQUIRE(game.RunUntil(firstShown));
    CHECK(CoinsOf(world, GunOf(world, world.FindActorByEntityId(entity))) == 9);
    CHECK(CoinsOf(world, GunOf(world, game.ExpandedOf(FirstInstance, Guid{}))) == 8);
}

// 같은 배치의 다른 Actor가 깨어나지 못해 배치를 통째로 되돌려도 자식의 값은 남는다.
TEST(PrefabStreaming_FailedSiblingKeepsChildValues) {
    PlacementScene scene("prefab-streaming-sibling");
    REQUIRE(scene.ready && AuthorTankPrefab(scene, true) && SavePlacedCells(scene));
    StreamedPrefabGame game(scene, {}, true);
    REQUIRE(game.ready);
    World& world = *game.world;
    // 배치가 펼친 탱크다.
    const auto tankOf = [&](const Guid& placement) noexcept {
        PrefabWorld& owner = *game.prefabs->Prefabs();
        const PrefabInstanceRecord* record =
            owner.FindInstance(owner.FindInstanceByGuid(PrefabInstanceKey(Guid{}, placement)));
        for (usize index = 0; record != nullptr && index < record->actors.Size(); ++index) {
            if (world.With<WorldSaveTank>(record->actors[index], [](WorldSaveTank&) noexcept {})) {
                return record->actors[index];
            }
        }

        return ObjectHandle{};
    };
    const auto shown = [&]() noexcept { return !tankOf(FirstInstance).IsNull(); };
    const auto leave = [&]() noexcept {
        game.source.location = Vec3d(DistantX, 0.0, 0.0);
        return game.RunUntil(
            [&]() noexcept { return !tankOf(SecondInstance).IsNull() && !shown(); });
    };
    REQUIRE(game.RunUntil(shown));
    const ObjectHandle tank = tankOf(FirstInstance);
    const Guid entity = world.GetEntityId(tank);
    REQUIRE(SetCoins(world, tank, 7) && SetCoins(world, GunOf(world, tank), 9));
    REQUIRE(leave());

    struct Failure {
        Guid tank;
        // 물건이 깨어날 때 본 총의 값이다.
        int32 gunCoins = -1;
    } failure{entity};
    WorldSaveDrop::SetAwakeHook(
        [](WorldSaveDrop& drop, void* user) noexcept {
            auto& seen = *static_cast<Failure*>(user);
            World& owner = drop.GetWorld();
            seen.gunCoins = CoinsOf(owner, GunOf(owner, owner.FindActorByEntityId(seen.tank)));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        },
        &failure);
    game.source.location = Vec3d{};
    const bool tried = game.RunUntil([&]() noexcept { return failure.gunCoins != -1; });
    WorldSaveDrop::SetAwakeHook(nullptr, nullptr);
    // 총이 값을 받은 뒤에 되돌렸다.
    REQUIRE(tried && failure.gunCoins == 9);
    CHECK(world.FindActorByEntityId(entity).IsNull());

    // 배치가 실패한 셀을 내렸다가 다시 올린다.
    REQUIRE(leave());
    game.source.location = Vec3d{};
    REQUIRE(game.RunUntil(shown));
    CHECK(CoinsOf(world, tankOf(FirstInstance)) == 7);
    CHECK(CoinsOf(world, GunOf(world, tankOf(FirstInstance))) == 9);
}

} // namespace rocks::prefab_streaming_runtime_tests_file
