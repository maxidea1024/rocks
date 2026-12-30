#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <Engine/Engine.h>
#include <SaveGame/SaveDataContent.h>
#include <SaveGameTestFixtures/HeroSave.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <World/WorldSettings.generated.h>
#include <WorldSave/Private/SavedWorldFormat.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 상태를 저장 객체에 담고 다음에 여는 World에 되돌리는 시험이다(Docs/Design/SaveGame.ko.md
// 7.1절 SV-D31·D32).
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::world_save_restore_tests_file {

using namespace world_save_test;
using save_game_fixture::HeroSave;

namespace {

constexpr AssetId OtherMapAsset{Guid{0x5753564dull, 2}};
constexpr Guid OtherDropEntity{0x57535645ull, 11};

const EngineSubsystemType RestoreOnly[] = {WorldSaveEngineSubsystem::Type()};

Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    if (auto registered = generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
        !registered) {
        return registered;
    }

    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

// 리플렉션 없이 상태만 담는 저장 객체다.
struct PlainSave final : SaveData {
    using SaveData::SaveData;
};

struct Receipt {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

WorldRestoreCallback OnRestored(Allocator& allocator, Receipt& receipt) noexcept {
    auto made =
        WorldRestoreCallback::TryCreate(allocator, [&receipt](Result<void> restored) noexcept {
            ++receipt.calls;
            receipt.error = restored ? ErrorCode::None : restored.Error();
        });
    return made ? Move(made.Value()) : WorldRestoreCallback();
}

// 실제 엔진에서 맵을 열고 닫는다. 맵에는 상자 둘이 있다.
struct RestoreScene {
    explicit RestoreScene(uint64 context) noexcept : authoring(context), body(authoring.allocator) {
        config.modules = &rocks::test::ProcessModules();
        config.subsystems = RestoreOnly;
        config.registerModuleTypes = &RegisterFixtureTypes;
        config.fixedFrameDeltaSeconds = FrameSeconds;
        auto made = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!made) {
            return;
        }

        engine = Move(made.Value());
        started = engine->Initialize(config).IsOk();
        ready = started && authoring.ready &&
                authoring.Author(body, [](World& world, ObjectHandle level) noexcept {
                    return !SpawnCrate(world, level, FirstEntity).IsNull() &&
                           !SpawnCrate(world, level, SecondEntity).IsNull();
                });
    }

    ~RestoreScene() {
        Stop();
        engine.Reset();
    }

    void Stop() noexcept {
        if (started) {
            started = false;
            CHECK(engine->Shutdown());
        }
    }

    WorldSaveEngineSubsystem& Restores() noexcept {
        return *engine->GetSubsystem<WorldSaveEngineSubsystem>();
    }

    // authority가 거짓이면 클라이언트의 World다.
    World* MakeWorld(bool authority = true) noexcept {
        const WorldSubsystemType subsystems[] = {WorldSaveSubsystem::Type(),
                                                 WorldSaveSubsystem::ClientGuardType()};
        WorldCreateDesc desc;
        desc.name = "Arena";
        desc.hasAuthority = authority;
        desc.subsystems = subsystems;
        auto made = engine->CreateWorld(desc);
        return made ? made.Value() : nullptr;
    }

    static LevelAdoptOptions MapOptions(AssetId map) noexcept {
        LevelAdoptOptions options;
        options.main = true;
        options.levelAsset = map;
        return options;
    }

    // world에 맵을 주 레벨로 올린다.
    bool OpenMap(World& world, AssetId map = MapAsset) noexcept {
        auto prepared = PrepareBody(allocator, world, body, MapOptions(map));
        return prepared && AdoptPreparedLevel(world, Move(prepared.Value())).IsOk();
    }

    // 새 World에서 맵을 연다.
    World* Open(AssetId map = MapAsset) noexcept {
        World* world = MakeWorld();
        return world != nullptr && OpenMap(*world, map) ? world : nullptr;
    }

    bool Close(World* world) noexcept {
        return engine->DestroyWorld(world).IsOk() && engine->RunFrame().IsOk();
    }

    bool Restore(const SaveData& data) noexcept {
        Receipt receipt;
        return Restores().Restore(data, OnRestored(allocator, receipt)) && engine->RunFrame() &&
               receipt.calls == 1 && receipt.error == ErrorCode::None;
    }

    static WorldSaveSubsystem& Save(World& world) noexcept {
        return *world.GetSubsystem<WorldSaveSubsystem>();
    }

    static int32 Coins(World& world, const Guid& entity) noexcept {
        auto coins =
            world.With<WorldSaveCrate>(world.FindActorByEntityId(entity),
                                       [](WorldSaveCrate& crate) noexcept { return crate.coins; });
        return coins ? coins.Value() : -1;
    }

    static bool SetCoins(World& world, const Guid& entity, int32 coins) noexcept {
        return world
            .With<WorldSaveCrate>(world.FindActorByEntityId(entity),
                                  [coins](WorldSaveCrate& crate) noexcept { crate.coins = coins; })
            .IsOk();
    }

    SystemAllocator allocator;
    SaveScene authoring;
    LevelBodyEncodeResult body;
    EngineConfig config;
    UniquePtr<Engine> engine;
    bool started = false;
    bool ready = false;
};

} // namespace

// 값, 파괴, 게임이 만든 Actor가 저장 내용의 byte를 거쳐 다음 World에 돌아온다. 그다음 World는
// 평범하게 열린다.
TEST(WorldSave_CaptureRestoresIntoTheNextWorld) {
    RestoreScene scene(60);
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(RestoreScene::SetCoins(*world, FirstEntity, ChangedCoins));
    REQUIRE(world->DestroyActor(world->FindActorByEntityId(SecondEntity)));
    const Vec3d at(5.0, 6.0, 7.0);
    REQUIRE(!SpawnDrop(*world, {}, DropEntity, ChangedCoins, at).IsNull());

    Array<uint8> content(scene.allocator);
    SaveDescription description;
    ObjectRegistry& objects = scene.engine->Objects();
    {
        auto hero = objects.NewObject<HeroSave>(objects.OwnerAccess(), ObjectTypeIdOf<HeroSave>());
        REQUIRE(hero);
        auto data = objects.Resolve<HeroSave>(objects.OwnerAccess(), hero.Value().Handle());
        REQUIRE(data);
        REQUIRE(RestoreScene::Save(*world).Capture(*world, *data.Value().Get().Value()));
        REQUIRE(EncodeSaveData(objects, objects.OwnerAccess(), hero.Value().Handle(), content,
                               description));
    }

    // 담은 뒤에도 World는 그대로 간다.
    CHECK(RestoreScene::Coins(*world, FirstEntity) == ChangedCoins);
    REQUIRE(scene.Close(world));

    auto loaded = DecodeSaveData(objects, objects.OwnerAccess(), description, content.View(), {},
                                 scene.allocator, nullptr);
    REQUIRE(loaded);
    Receipt receipt;
    {
        auto data = objects.Resolve<SaveData>(objects.OwnerAccess(), loaded.Value().Handle());
        REQUIRE(data);
        REQUIRE(scene.Restores().Restore(*data.Value().Get().Value(),
                                         OnRestored(scene.allocator, receipt)));
    }

    loaded.Value().Reset();
    CHECK(receipt.calls == 0 && !scene.Restores().HasPendingState());
    REQUIRE(scene.engine->RunFrame());
    CHECK(receipt.calls == 1 && receipt.error == ErrorCode::None);
    CHECK(scene.Restores().HasPendingState());

    world = scene.Open();
    REQUIRE(world != nullptr);
    CHECK(!scene.Restores().HasPendingState());
    CHECK(RestoreScene::Coins(*world, FirstEntity) == ChangedCoins);
    CHECK(world->FindActorByEntityId(SecondEntity).IsNull());
    CHECK(RestoreScene::Save(*world).IsActorRemoved(SecondEntity));
    const DropView drop = ReadDrop(*world, DropEntity);
    CHECK(drop.coins == ChangedCoins && drop.coinsAtAwake == ChangedCoins && drop.saves);
    CHECK(RootLocation(*world, world->FindActorByEntityId(DropEntity)) ==
          at + Vec3d(WorldSaveDrop::DefaultRootX, 0.0, 0.0));
    CHECK(RestoreScene::Save(*world).SavedSpawnCount() == 0);
    REQUIRE(scene.Close(world));

    world = scene.Open();
    REQUIRE(world != nullptr);
    CHECK(RestoreScene::Coins(*world, FirstEntity) == LevelCoins);
    CHECK(!world->FindActorByEntityId(SecondEntity).IsNull());
    CHECK(world->FindActorByEntityId(DropEntity).IsNull());
}

// 저장 하나가 맵마다 상태를 따로 가진다. 상태가 없는 맵은 평범하게 열린다.
TEST(WorldSave_EachMapKeepsItsOwnState) {
    RestoreScene scene(61);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    int32 coins = 100;
    for (const AssetId map : {MapAsset, OtherMapAsset, MapAsset}) {
        World* world = scene.Open(map);
        REQUIRE(world != nullptr && RestoreScene::SetCoins(*world, FirstEntity, ++coins));
        REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
        REQUIRE(scene.Close(world));
    }

    Array<Guid> maps(scene.allocator);
    REQUIRE(save.ListWorldStates(maps));
    REQUIRE(maps.Size() == 2);
    CHECK(maps.Contains(MapAsset.value) && maps.Contains(OtherMapAsset.value));
    REQUIRE(scene.Restore(save));
    World* world = scene.Open(OtherMapAsset);
    REQUIRE(world != nullptr);
    CHECK(RestoreScene::Coins(*world, FirstEntity) == 102);
    REQUIRE(scene.Close(world));

    REQUIRE(save.RemoveWorldState(OtherMapAsset.value));
    CHECK(!save.RemoveWorldState(OtherMapAsset.value));
    REQUIRE(scene.Restore(save));
    world = scene.Open(OtherMapAsset);
    REQUIRE(world != nullptr);
    CHECK(RestoreScene::Coins(*world, FirstEntity) == LevelCoins);
    // 처음 연 World가 이미 가져갔다.
    CHECK(!scene.Restores().HasPendingState());
}

// 주 레벨이 에셋이 아니면 담을 이름이 없다. 실패하면 저장 객체는 그대로다.
TEST(WorldSave_CaptureNeedsAnAssetMap) {
    RestoreScene scene(62);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    CHECK(RestoreScene::Save(*world).Capture(*world, save).Error() == ErrorCode::Unsupported);
    REQUIRE(scene.OpenMap(*world, AssetId{}));
    CHECK(RestoreScene::Save(*world).Capture(*world, save).Error() == ErrorCode::Unsupported);
    Array<Guid> maps(scene.allocator);
    REQUIRE(save.ListWorldStates(maps));
    CHECK(maps.IsEmpty());
}

// 틀린 상태는 그 자리에서 거부하고 앞선 Restore를 건드리지 않는다.
TEST(WorldSave_RestoreRejectsDamagedState) {
    RestoreScene scene(63);
    REQUIRE(scene.ready);
    PlainSave empty(scene.allocator);
    REQUIRE(scene.Restore(empty));
    PlainSave save(scene.allocator);
    Receipt receipt;
    WorldSaveEngineSubsystem& restores = scene.Restores();
    const uint8 damaged[] = {'R', 'W', 'S', 'T', 1};
    REQUIRE(save.SetWorldState(MapAsset.value, damaged));
    LogProbe log("could not be read", LogLevel::Error);
    REQUIRE(log.started);
    CHECK(restores.Restore(save, OnRestored(scene.allocator, receipt)).Error() ==
          ErrorCode::CorruptData);
    const uint8 newer[] = {'R', 'W', 'S', 'T', world_save::SavedWorldFormatVersion + 1, 0, 0, 0};
    REQUIRE(save.SetWorldState(MapAsset.value, newer));
    CHECK(restores.Restore(save, OnRestored(scene.allocator, receipt)).Error() ==
          ErrorCode::Unsupported);
    CHECK(log.Count() == 2);
    CHECK(restores.Restore(empty, {}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.engine->RunFrame());
    CHECK(receipt.calls == 0 && restores.HasPendingState());
}

// 새 Restore와 CancelRestore는 앞선 것을 취소하고, 엔진이 끝나면 남은 것이 취소된다. 콜백은 늘 한
// 번씩 온다.
TEST(WorldSave_RestoreReportsCancellation) {
    RestoreScene scene(64);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    WorldSaveEngineSubsystem& restores = scene.Restores();
    Receipt first;
    Receipt second;
    REQUIRE(restores.Restore(save, OnRestored(scene.allocator, first)));
    REQUIRE(restores.Restore(save, OnRestored(scene.allocator, second)));
    CHECK(first.calls == 0);
    REQUIRE(scene.engine->RunFrame());
    CHECK(first.calls == 1 && first.error == ErrorCode::Cancelled);
    CHECK(second.calls == 1 && second.error == ErrorCode::None);
    CHECK(restores.HasPendingState());
    restores.CancelRestore();
    CHECK(!restores.HasPendingState());

    Receipt third;
    REQUIRE(restores.Restore(save, OnRestored(scene.allocator, third)));
    restores.CancelRestore();
    REQUIRE(scene.engine->RunFrame());
    CHECK(third.calls == 1 && third.error == ErrorCode::Cancelled && !restores.HasPendingState());

    Receipt last;
    REQUIRE(restores.Restore(save, OnRestored(scene.allocator, last)));
    scene.Stop();
    CHECK(last.calls == 1 && last.error == ErrorCode::Cancelled);
}

// 맵을 열지 못하고 끝난 World는 상태를 돌려준다. 준비한 맵을 바꾸면 바뀐 맵의 상태를 쓴다.
TEST(WorldSave_UnusedStateReturns) {
    RestoreScene scene(65);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.Open();
    REQUIRE(world != nullptr && RestoreScene::SetCoins(*world, FirstEntity, ChangedCoins));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save) && scene.Close(world));
    REQUIRE(scene.Restore(save));

    world = scene.MakeWorld();
    REQUIRE(world != nullptr && scene.Restores().HasPendingState());
    {
        auto prepared =
            PrepareBody(scene.allocator, *world, scene.body, RestoreScene::MapOptions(MapAsset));
        REQUIRE(prepared);
        CHECK(!scene.Restores().HasPendingState());
    }

    REQUIRE(scene.Close(world));
    REQUIRE(scene.Restores().HasPendingState());

    world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    {
        auto prepared = PrepareBody(scene.allocator, *world, scene.body,
                                    RestoreScene::MapOptions(OtherMapAsset));
        REQUIRE(prepared);
    }

    REQUIRE(world->Objects().Collect(world->Access()));
    REQUIRE(scene.OpenMap(*world));
    CHECK(RestoreScene::Coins(*world, FirstEntity) == ChangedCoins);
    CHECK(!scene.Restores().HasPendingState());
}

// 이미 맵을 연 World와 주 레벨이 아닌 레벨은 상태를 가져가지 않는다.
TEST(WorldSave_OpenWorldsDoNotTakeTheState) {
    RestoreScene scene(66);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.Open();
    REQUIRE(world != nullptr && RestoreScene::SetCoins(*world, FirstEntity, ChangedCoins));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save));
    REQUIRE(scene.Restore(save));
    LevelAdoptOptions extra;
    extra.levelAsset = OtherMapAsset;
    extra.levelInstanceGuid = Guid{0x57535649ull, 9};
    auto prepared = PrepareBody(scene.allocator, *world, scene.body, Move(extra));
    REQUIRE(prepared && AdoptPreparedLevel(*world, Move(prepared.Value())));
    CHECK(scene.Restores().HasPendingState());
}

// 스크립트 단계가 끝나기를 기다리는 파괴도 이미 지운 것으로 담는다.
TEST(WorldSave_CaptureSkipsRequestedDestroys) {
    RestoreScene scene(68);
    REQUIRE(scene.ready);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(RestoreScene::SetCoins(*world, FirstEntity, ChangedCoins));
    const ObjectHandle drop = SpawnDrop(*world, {}, DropEntity, 1);
    REQUIRE(!drop.IsNull());
    PlainSave save(scene.allocator);
    world->BeginScriptEntry();
    const bool requested = world->DestroyActor(world->FindActorByEntityId(FirstEntity)).IsOk() &&
                           world->DestroyActor(drop).IsOk() && !world->IsPendingDestroy(drop);
    const bool captured = RestoreScene::Save(*world).Capture(*world, save).IsOk();
    world->EndScriptEntry();
    REQUIRE(requested && captured);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(save.ReadWorldState(MapAsset.value, bytes));
    auto read = world_save::ReadSavedWorld(scene.allocator, bytes.View());
    REQUIRE(read);
    CHECK(read.Value().removed.Contains(FirstEntity) && read.Value().removed.Count() == 1);
    CHECK(read.Value().actors.Count() == 0 && read.Value().spawned.IsEmpty());
    REQUIRE(scene.Close(world));
}

// 되살리는 도중에 담아도 아직 만들지 않은 것이 빠지지 않는다. 깨어나는 중인 것의 자리도 맞다.
TEST(WorldSave_CaptureDuringRespawnIsComplete) {
    RestoreScene scene(67);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    REQUIRE(!SpawnDrop(*world, {}, DropEntity, 1, Vec3d(100.0, 0.0, 0.0)).IsNull());
    REQUIRE(!SpawnDrop(*world, {}, OtherDropEntity, 2, Vec3d(100.0, 0.0, 0.0)).IsNull());
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save) && scene.Close(world));
    REQUIRE(scene.Restore(save));

    PlainSave during(scene.allocator);
    WorldSaveDrop::SetAwakeHook(
        [](WorldSaveDrop& drop, void* user) noexcept {
            World& owner = drop.GetWorld();
            return RestoreScene::Save(owner).Capture(owner, *static_cast<PlainSave*>(user));
        },
        &during);
    world = scene.Open();
    WorldSaveDrop::SetAwakeHook(nullptr, nullptr);
    REQUIRE(world != nullptr);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(during.ReadWorldState(MapAsset.value, bytes));
    auto read = world_save::ReadSavedWorld(scene.allocator, bytes.View());
    REQUIRE(read);
    CHECK(read.Value().spawned.Size() == 2);
    const Vec3d placed(100.0 + WorldSaveDrop::DefaultRootX, 0.0, 0.0);
    for (const world_save::SavedSpawn& spawn : read.Value().spawned) {
        const world_save::SavedActor* state = spawn.actors.Find(spawn.id);
        CHECK(state != nullptr && state->hasRoot && state->rootWorld.translation == placed);
    }

    CHECK(ReadDrop(*world, DropEntity).coins == 1 && ReadDrop(*world, OtherDropEntity).coins == 2);
}

// 클라이언트의 상태는 서버가 정한다. 클라이언트 World를 열면 맡겨 둔 상태를 버려, 접속을 끊고 여는
// World가 가져가지 않는다.
TEST(WorldSave_ClientWorldDropsTheState) {
    RestoreScene scene(69);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.Open();
    REQUIRE(world != nullptr && RestoreScene::SetCoins(*world, FirstEntity, ChangedCoins));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save) && scene.Close(world));
    REQUIRE(scene.Restore(save) && scene.Restores().HasPendingState());

    LogProbe log("is dropped because World Arena is a client");
    REQUIRE(log.started);
    world = scene.MakeWorld(false);
    REQUIRE(world != nullptr);
    CHECK(world->GetSubsystem<WorldSaveSubsystem>() == nullptr);
    CHECK(world->GetSaveSource() == nullptr);
    CHECK(!scene.Restores().HasPendingState());
    CHECK(log.Count() == 1);
    REQUIRE(scene.OpenMap(*world));
    CHECK(RestoreScene::Coins(*world, FirstEntity) == LevelCoins);
    REQUIRE(scene.Close(world));

    world = scene.Open();
    REQUIRE(world != nullptr);
    CHECK(RestoreScene::Coins(*world, FirstEntity) == LevelCoins);
    REQUIRE(scene.Close(world));

    // 맡긴 것이 없으면 조용하다.
    world = scene.MakeWorld(false);
    REQUIRE(world != nullptr);
    CHECK(log.Count() == 1);
}

// 아직 끝나지 않은 Restore도 버린다. 콜백은 Cancelled로 한 번 온다.
TEST(WorldSave_ClientWorldCancelsARunningRestore) {
    RestoreScene scene(70);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    WorldSaveEngineSubsystem& restores = scene.Restores();
    Receipt receipt;
    REQUIRE(restores.Restore(save, OnRestored(scene.allocator, receipt)));
    REQUIRE(restores.IsRestoring());
    LogProbe log("is dropped because World Arena is a client");
    REQUIRE(log.started);
    REQUIRE(scene.MakeWorld(false) != nullptr);
    CHECK(!restores.IsRestoring() && log.Count() == 1);
    REQUIRE(scene.engine->RunFrame());
    CHECK(receipt.calls == 1 && receipt.error == ErrorCode::Cancelled);
    CHECK(!restores.HasPendingState());
}

// 클라이언트도 알아야 했던 파괴는 저장을 거쳐도 남는다. 다음 서버가 접속한 클라이언트에 알린다.
TEST(WorldSave_RestoreTellsClientsOfOldDestroys) {
    RestoreScene scene(71);
    REQUIRE(scene.ready);
    PlainSave save(scene.allocator);
    World* world = scene.Open();
    REQUIRE(world != nullptr);
    // 레벨에서는 둘 다 복제하지 않는다. 하나만 게임이 켰다.
    REQUIRE(world->With<Actor>(world->FindActorByEntityId(SecondEntity),
                               [](Actor& actor) noexcept { return actor.SetReplicated(true); }));
    REQUIRE(world->DestroyActor(world->FindActorByEntityId(FirstEntity)));
    REQUIRE(world->DestroyActor(world->FindActorByEntityId(SecondEntity)));
    REQUIRE(RestoreScene::Save(*world).Capture(*world, save) && scene.Close(world));
    REQUIRE(scene.Restore(save));

    world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    world->SetKeepsPlacedNetActors(true);
    REQUIRE(scene.OpenMap(*world) && scene.engine->RunFrame());
    CHECK(RestoreScene::Save(*world).IsActorRemoved(FirstEntity));
    CHECK(RestoreScene::Save(*world).IsActorRemoved(SecondEntity));
    const Span<const Guid> removed = world->RemovedNetActors(world->MainLevel());
    CHECK(removed.Size() == 1 && removed[0] == SecondEntity);
}

} // namespace rocks::world_save_restore_tests_file
