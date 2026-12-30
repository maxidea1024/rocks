#include "WorldSaveTestSupport.h"

// 레벨이 내려갔다 올라올 때 저장 표시 필드가 돌아오는지 본다(Docs/Design/SaveGame.ko.md 7.1절
// SV-D25–D28).
namespace rocks::world_save_value_tests_file {

using namespace world_save_test;

namespace {

constexpr int32 LevelPlain = 3;
constexpr int32 LevelCharge = 40;
constexpr int32 ChangedCharge = 7;
constexpr Guid FirstInstance{0x57535649ull, 1};
constexpr Guid SecondInstance{0x57535649ull, 2};

bool AuthorCrate(SaveScene& scene, LevelBodyEncodeResult& body, int32 coins = LevelCoins,
                 StringView note = "level") noexcept {
    return scene.Author(body, [&](World& world, ObjectHandle level) noexcept {
        return world
            .With<WorldSaveCrate>(SpawnCrate(world, level, FirstEntity, coins),
                                  [&](WorldSaveCrate& crate) noexcept {
                                      crate.plain = LevelPlain;
                                      return crate.note.TryAssign(note);
                                  })
            .IsOk();
    });
}

// 전지를 루트로 가진 상자다.
bool AuthorPowered(SaveScene& scene, LevelBodyEncodeResult& body) noexcept {
    return scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        const ObjectHandle actor = SpawnCrate(world, level, FirstEntity);
        return !AddBatteryRoot(world, actor, LevelCharge).IsNull();
    });
}

struct BatteryView {
    int32 charge = -1;
    int32 chargeAtRegister = -1;
};

BatteryView ReadBattery(SaveScene& scene) noexcept {
    auto read = scene.world->With<WorldSaveBattery>(
        RootOf(*scene.world, scene.Find(FirstEntity)), [](WorldSaveBattery& value) noexcept {
            return BatteryView{value.charge, value.chargeAtRegister};
        });
    return read ? read.Value() : BatteryView{};
}

bool SetCharge(SaveScene& scene, int32 charge) noexcept {
    return scene.world
        ->With<WorldSaveBattery>(
            RootOf(*scene.world, scene.Find(FirstEntity)),
            [charge](WorldSaveBattery& value) noexcept { value.charge = charge; })
        .IsOk();
}

} // namespace

// 바뀐 저장 필드가 OnAwake 전에 돌아온다. 표시 없는 필드는 레벨 값이고 약한 참조는 null이다. 다시
// 내렸다 올려도 되돌린 값이 남는다.
TEST(WorldSave_KeepsValuesAcrossUnload) {
    SaveScene scene(1);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorCrate(scene, body));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull());
    CHECK(scene.Edit<WorldSaveCrate>(FirstEntity, [&](WorldSaveCrate& crate) noexcept {
        CHECK(crate.coinsAtAwake == LevelCoins);
        crate.coins = ChangedCoins;
        CHECK(crate.note.TryAssign("changed"));
        crate.stats.kills = 2;
        crate.stats.deaths = 4;
        crate.target.entity = SecondEntity;
        CHECK(crate.target.subPath.TryAssign("Door"));
        crate.nearby = WeakObjectRef<Object>(scene.Find(FirstEntity));
        crate.plain = 77;
    }));

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Unload(level));
        CHECK(scene.Find(FirstEntity).IsNull());
        CHECK(scene.save->SavedActorCount() == 1);
        level = scene.Load(body);
        REQUIRE(!level.IsNull());
        CHECK(scene.Edit<WorldSaveCrate>(FirstEntity, [&](WorldSaveCrate& crate) noexcept {
            CHECK(crate.coins == ChangedCoins && crate.coinsAtAwake == ChangedCoins);
            CHECK(crate.awakeCount == 1);
            CHECK(crate.note.View() == "changed");
            CHECK(crate.stats.kills == 2 && crate.stats.deaths == 4);
            CHECK(crate.target.entity == SecondEntity && crate.target.subPath.View() == "Door");
            CHECK(crate.nearby.Handle().IsNull());
            CHECK(crate.plain == LevelPlain);
        }));
    }

    CHECK(!scene.save->IsActorRemoved(FirstEntity));
}

// 바꾸지 않은 필드는 담지 않으므로 고친 레벨의 값을 따른다.
TEST(WorldSave_UnchangedFieldsFollowTheLevel) {
    SaveScene scene(2);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult revised(scene.allocator);
    REQUIRE(AuthorCrate(scene, body) && AuthorCrate(scene, revised, 50, "revised"));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins));
    REQUIRE(scene.Unload(level));
    level = scene.Load(revised);
    REQUIRE(!level.IsNull());
    CHECK(scene.Edit<WorldSaveCrate>(FirstEntity, [](WorldSaveCrate& crate) noexcept {
        CHECK(crate.coins == ChangedCoins);
        CHECK(crate.note.View() == "revised");
    }));
}

// 바뀐 것이 없거나 레벨 값으로 돌려놓았으면 아무것도 담지 않는다.
TEST(WorldSave_NothingChangedStoresNothing) {
    SaveScene scene(3);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult revised(scene.allocator);
    REQUIRE(AuthorCrate(scene, body) && AuthorCrate(scene, revised, 50));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 0);
    level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) &&
            scene.SetCoins(FirstEntity, LevelCoins) && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 0);
    REQUIRE(!scene.Load(revised).IsNull());
    CHECK(scene.Coins(FirstEntity) == 50);
}

// 되돌린 필드는 레벨 값과 견줄 수 없으므로 레벨 값과 같아져도 계속 담는다.
TEST(WorldSave_RestoredFieldStaysSaved) {
    SaveScene scene(4);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult revised(scene.allocator);
    REQUIRE(AuthorCrate(scene, body) && AuthorCrate(scene, revised, 50));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) && scene.Unload(level));
    level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, LevelCoins) && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 1);
    REQUIRE(!scene.Load(revised).IsNull());
    CHECK(scene.Coins(FirstEntity) == LevelCoins);
}

// 같은 레벨을 두 번 올려도 인스턴스마다 따로 담는다.
TEST(WorldSave_LevelInstancesKeepTheirOwnValues) {
    SaveScene scene(5);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorCrate(scene, body));
    const auto load = [&](const Guid& instance, Guid& entity) noexcept {
        LevelAdoptOptions options;
        options.levelInstanceGuid = instance;
        const ObjectHandle level = scene.Load(body, Move(options));
        (void)scene.world->With<Level>(level, [&](Level& value) noexcept {
            for (const ObjectHandle actor : value.Actors()) {
                if (scene.world->With<WorldSaveCrate>(actor, [](WorldSaveCrate&) noexcept {})) {
                    entity = scene.world->GetEntityId(actor);
                }
            }
        });
        return level;
    };
    Guid first{};
    Guid second{};
    const ObjectHandle firstLevel = load(FirstInstance, first);
    const ObjectHandle secondLevel = load(SecondInstance, second);
    REQUIRE(!firstLevel.IsNull() && !secondLevel.IsNull());
    REQUIRE(first != Guid{} && second != Guid{} && first != second && first != FirstEntity);
    REQUIRE(scene.SetCoins(first, ChangedCoins));
    REQUIRE(scene.Unload(firstLevel) && scene.Unload(secondLevel));
    CHECK(scene.save->SavedActorCount() == 1);
    REQUIRE(!load(SecondInstance, second).IsNull() && !load(FirstInstance, first).IsNull());
    CHECK(scene.Coins(first) == ChangedCoins && scene.Coins(second) == LevelCoins);
}

// Component의 값도 OnRegister 전에 돌아온다. 게임이 지운 Component는 레벨과 함께 돌아온다.
TEST(WorldSave_ComponentValuesRestoreBeforeRegister) {
    SaveScene scene(6);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorPowered(scene, body));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull());
    CHECK(ReadBattery(scene).chargeAtRegister == LevelCharge);
    REQUIRE(SetCharge(scene, ChangedCharge) && scene.Unload(level));
    level = scene.Load(body);
    REQUIRE(!level.IsNull());
    CHECK(ReadBattery(scene).charge == ChangedCharge &&
          ReadBattery(scene).chargeAtRegister == ChangedCharge);
    CHECK(scene.Coins(FirstEntity) == LevelCoins);

    const ObjectHandle battery = RootOf(*scene.world, scene.Find(FirstEntity));
    REQUIRE(scene.world->DestroyComponent(battery) && scene.Frame() && scene.Unload(level));
    REQUIRE(!scene.Load(body).IsNull());
    CHECK(ReadBattery(scene).charge == ChangedCharge);
}

// 레벨에서 잠시 빠진 Component와 Actor의 기록은 남아 있다가 돌아오면 쓴다.
TEST(WorldSave_KeepsRecordsOfMissingContent) {
    SaveScene scene(7);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult plain(scene.allocator);
    LevelBodyEncodeResult empty(scene.allocator);
    REQUIRE(AuthorPowered(scene, body) && AuthorCrate(scene, plain));
    REQUIRE(scene.Author(empty, [](World&, ObjectHandle) noexcept { return true; }));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && SetCharge(scene, ChangedCharge) && scene.Unload(level));

    level = scene.Load(empty);
    REQUIRE(!level.IsNull() && scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 1);
    level = scene.Load(plain);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) && scene.Unload(level));
    REQUIRE(!scene.Load(body).IsNull());
    CHECK(scene.Coins(FirstEntity) == ChangedCoins);
    CHECK(ReadBattery(scene).charge == ChangedCharge);
}

// 같은 Entity ID의 클래스가 바뀌었으면 경고하고 쓰지 않는다. 기록은 남는다.
TEST(WorldSave_ClassChangeKeepsTheLevelValues) {
    SaveScene scene(8);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    LevelBodyEncodeResult replaced(scene.allocator);
    REQUIRE(AuthorCrate(scene, body));
    REQUIRE(scene.Author(replaced, [](World& world, ObjectHandle level) noexcept {
        return !SpawnAs<WorldSaveLinkActor>(world, level, FirstEntity).IsNull();
    }));
    ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) && scene.Unload(level));
    {
        LogProbe log("was saved with the class");
        REQUIRE(log.started);
        level = scene.Load(replaced);
        REQUIRE(!level.IsNull());
        CHECK(log.Count() == 1);
    }

    CHECK(scene.Edit<WorldSaveLinkActor>(
        FirstEntity, [](WorldSaveLinkActor& value) noexcept { CHECK(value.count == 0); }));
    REQUIRE(scene.Unload(level) && !scene.Load(body).IsNull());
    CHECK(scene.Coins(FirstEntity) == ChangedCoins);
}

// 강한 참조가 든 객체는 Error를 내고 담지 않는다. 참조가 비어 있으면 담는다.
TEST(WorldSave_StrongReferenceIsRejected) {
    SaveScene scene(9);
    REQUIRE(scene.ready && scene.save != nullptr);
    const auto author = [&](LevelBodyEncodeResult& body, bool linked) noexcept {
        return scene.Author(body, [linked](World& world, ObjectHandle level) noexcept {
            const ObjectHandle target = SpawnCrate(world, level, SecondEntity);
            const ObjectHandle actor = SpawnAs<WorldSaveLinkActor>(world, level, FirstEntity);
            return !target.IsNull() &&
                   world
                       .With<WorldSaveLinkActor>(actor,
                                                 [&](WorldSaveLinkActor& value) noexcept {
                                                     return linked ? world.Objects().SetReference(
                                                                         world.Access(), actor,
                                                                         value.link, target)
                                                                   : Result<void>::Success();
                                                 })
                       .IsOk();
        });
    };
    LevelBodyEncodeResult linked(scene.allocator);
    LevelBodyEncodeResult unlinked(scene.allocator);
    REQUIRE(author(linked, true) && author(unlinked, false));
    const auto setCount = [&]() noexcept {
        return scene.Edit<WorldSaveLinkActor>(
            FirstEntity, [](WorldSaveLinkActor& value) noexcept { value.count = 3; });
    };
    const auto count = [&]() noexcept {
        auto read = scene.world->With<WorldSaveLinkActor>(
            scene.Find(FirstEntity),
            [](WorldSaveLinkActor& value) noexcept { return value.count; });
        return read ? read.Value() : -1;
    };
    {
        LogProbe log("refers to another object", LogLevel::Error);
        REQUIRE(log.started);
        const ObjectHandle level = scene.Load(linked);
        REQUIRE(!level.IsNull());
        CHECK(log.Count() == 1);
        REQUIRE(setCount() && scene.Unload(level));
        CHECK(scene.save->SavedActorCount() == 0);
    }

    ObjectHandle level = scene.Load(unlinked);
    REQUIRE(!level.IsNull() && setCount() && scene.Unload(level));
    level = scene.Load(unlinked);
    REQUIRE(!level.IsNull());
    CHECK(count() == 3);

    // 게임 중에 참조를 채우면 앞서 담은 값을 지킨다.
    CHECK(scene.Edit<WorldSaveLinkActor>(FirstEntity, [&](WorldSaveLinkActor& value) noexcept {
        value.count = 8;
        CHECK(scene.world->Objects().SetReference(scene.world->Access(), scene.Find(FirstEntity),
                                                  value.link, scene.Find(SecondEntity)));
    }));
    LogProbe log("could not be saved", LogLevel::Error);
    REQUIRE(log.started && scene.Unload(level));
    CHECK(log.Count() == 1);
    REQUIRE(!scene.Load(unlinked).IsNull());
    CHECK(count() == 3);
}

// 준비만 하고 버린 레벨은 기록을 바꾸지 않는다.
TEST(WorldSave_DroppedPreparedLevelChangesNothing) {
    SaveScene scene(10);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorCrate(scene, body));
    const ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull() && scene.SetCoins(FirstEntity, ChangedCoins) && scene.Unload(level));
    {
        auto prepared = scene.Prepare(body);
        REQUIRE(prepared);
    }

    scene.world->RequestFullCollection();
    REQUIRE(scene.Frame());
    CHECK(scene.save->SavedActorCount() == 1);
    REQUIRE(!scene.Load(body).IsNull());
    CHECK(scene.Coins(FirstEntity) == ChangedCoins);
}

// savesWithWorld를 켜지 않은 게임 중 생성 Actor는 담지 않는다. 파괴해도 기록이 없다.
TEST(WorldSave_SpawnedActorsAreNotSaved) {
    SaveScene scene(11);
    REQUIRE(scene.ready && scene.save != nullptr);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(AuthorCrate(scene, body));
    const ObjectHandle level = scene.Load(body);
    REQUIRE(!level.IsNull());
    const ObjectHandle spawned = SpawnCrate(*scene.world, level, SecondEntity);
    REQUIRE(!spawned.IsNull() && scene.SetCoins(SecondEntity, ChangedCoins));
    REQUIRE(scene.Unload(level));
    CHECK(scene.save->SavedActorCount() == 0 && !scene.save->IsActorRemoved(SecondEntity));
    CHECK(scene.save->SavedSpawnCount() == 0);

    const ObjectHandle again = scene.Load(body);
    REQUIRE(!again.IsNull());
    const ObjectHandle other = SpawnCrate(*scene.world, again, SecondEntity);
    REQUIRE(!other.IsNull() && scene.world->DestroyActor(other) && scene.Frame());
    CHECK(!scene.save->IsActorRemoved(SecondEntity));
}

// 편집 World에는 Subsystem을 만들지 않는다.
TEST(WorldSave_EditorWorldHasNoSubsystem) {
    SaveScene scene(12, WorldKind::Editor);
    REQUIRE(scene.ready);
    CHECK(scene.save == nullptr && scene.world->GetSaveSource() == nullptr);
}

} // namespace rocks::world_save_value_tests_file
