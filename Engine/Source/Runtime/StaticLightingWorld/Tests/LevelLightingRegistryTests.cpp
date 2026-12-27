#include "../Private/LevelLightingCopy.h"
#include "LevelLightingRegistryFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

// 레벨 조명 자료 등록부 시험이다(Docs/Design/Ignis 14.6.8절). 장면은
// LevelLightingRegistryFixture.h에 있고 에디터 유효성 판정은 LightingValidityTests.cpp가 본다.
using namespace rocks;
namespace level_lighting_registry_tests_file {

using namespace rocks::lighting_registry_test;

// 상주한 자료는 편입 때 바로, 상주하지 않은 자료는 다음 Pump에 올라 Registered가 온다. 찾기 결과는
// 테이블 사본(적재 규칙 적용)·atlas 텍스처 id·lease를 주고, 다른 Level을 올린 뒤에도 같은 주소다.
// 내리면 Unregistering이 사본이 아직 있을 때 오고 그 뒤에는 찾지 못한다.
TEST(StaticLightingWorld_RegistryRegistersResidentAndRequested) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(true);
    const AuthoredLevel second = scene.Author(false);
    REQUIRE(!first.level.IsNull() && !second.level.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    // A는 미리 상주한다 — 편입 알림 안에서 바로 올라간다.
    AssetLease resident;
    REQUIRE(scene.MakeResident(LitAId, resident));
    const ObjectHandle levelA = scene.Adopt(first, LitAId, {}, true);
    REQUIRE(!levelA.IsNull());
    CHECK(registry.IsRegistered(levelA));
    REQUIRE(changes.count == 1u);
    CHECK(changes.Has(0, levelA, LevelLightingChange::Registered));
    CHECK(changes.addBusy && changes.removeBusy && changes.bindBusy);
    // 편입 알림 안에서 올라갔어도 주 Level 볼륨은 기준 볼륨이다.
    CHECK(changes.isBase[0]);
    const LightmapInstanceFound foundA = registry.FindInstance(LitKey(1), 0);
    REQUIRE(foundA.IsFound());
    CHECK(foundA.level == levelA);
    CHECK(foundA.entry->key == LitKey(1));
    // 적재 규칙(UE LightMap.cpp:3214–3221): LQ scale ≥ 0, add ≥ 0.01.
    CHECK(foundA.entry->scaleVectors[2].x == 0.0f);
    CHECK(foundA.entry->addVectors[2].x >= 0.01f);
    REQUIRE(foundA.entry->irrelevantLights.Size() == 1u);
    CHECK(foundA.entry->irrelevantLights[0] == LitKey(0x99));
    REQUIRE(foundA.atlas != nullptr);
    CHECK(foundA.atlas->hqCoefficients == FixedId(LitTextureIds[0]));
    CHECK(foundA.atlas->lqCoefficients == FixedId(LitTextureIds[1]));
    CHECK(foundA.atlas->skyOcclusion == FixedId(LitTextureIds[2]));
    CHECK(foundA.atlas->staticShadow == FixedId(LitTextureIds[3]));
    REQUIRE(foundA.lease != nullptr);
    CHECK(foundA.lease->IsValid() && foundA.lease->Asset() == FixedId(LitAId));
    CHECK(!registry.FindInstance(LitKey(1), 1).IsFound());
    const LightBakeLightFound lightA = registry.FindLight(LitKey(0x101));
    REQUIRE(lightA.IsFound());
    CHECK(lightA.entry->depthMap.sizeX == LitDepthSize);
    const VolumeLightmapFound volumeA = registry.FindVolume(levelA);
    REQUIRE(volumeA.IsFound());
    CHECK(volumeA.level == levelA && volumeA.dataLevel == levelA && volumeA.isBase);
    CHECK(volumeA.entry->data.bounds.min.x == LitOwnVolumeMark);

    // B는 상주하지 않는다 — 요청하고 다음 Pump에 올라간다.
    const ObjectHandle levelB = scene.Adopt(second, LitBId);
    REQUIRE(!levelB.IsNull());
    CHECK(registry.IsPending(levelB));
    CHECK(!registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK(changes.count == 1u);
    REQUIRE(scene.rig.Settle());
    CHECK(registry.IsRegistered(levelB));
    REQUIRE(changes.count == 2u);
    CHECK(changes.Has(1, levelB, LevelLightingChange::Registered));
    const LightmapInstanceFound foundB = registry.FindInstance(LitKey(2), 0);
    CHECK(foundB.IsFound() && foundB.level == levelB);
    const VolumeLightmapFound volumeB = registry.FindVolume(levelB);
    CHECK(volumeB.IsFound() && !volumeB.isBase);
    // A의 결과는 B를 올린 뒤에도 같은 사본이다.
    const LightmapInstanceFound again = registry.FindInstance(LitKey(1), 0);
    CHECK(again.entry == foundA.entry && again.atlas == foundA.atlas &&
          again.lease == foundA.lease);
    usize volumes = 0;
    registry.ForEachVolume([&volumes](const VolumeLightmapFound& found) noexcept {
        volumes += found.IsFound() ? 1 : 0;
    });
    CHECK(volumes == 2u);
    LevelLightingRegistryStats stats = registry.Stats();
    CHECK(stats.registered == 2u && stats.pending == 0u && stats.failed == 0u);

    // 내리기: Unregistering은 사본이 아직 있을 때 온다.
    changes.watched = levelA;
    changes.watchedKey = LitKey(1);
    REQUIRE(scene.world->DestroyLevel(levelA));
    REQUIRE(changes.count == 3u);
    CHECK(changes.Has(2, levelA, LevelLightingChange::Unregistering));
    CHECK(changes.watchedFound);
    // 내리는 알림 안에서도 아직 주 Level이다.
    CHECK(changes.isBase[2]);
    CHECK(!registry.FindInstance(LitKey(1), 0).IsFound());
    CHECK(!registry.IsRegistered(levelA));
    CHECK(registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK(registry.Stats().registered == 1u);
    CHECK(logs.Unloadable() == 0u);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 색인에 없는 자료·형이 다른 자료(상주 경로와 요청 경로)·손상 자료(Validate 실패)는 Warning 하나
// 뒤 올리지 않는다. 자료 id가 없는 Level은 맡지 않는다.
TEST(StaticLightingWorld_RegistryRejectsUnloadableData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    AuthoredLevel levels[5];
    for (AuthoredLevel& level : levels) {
        level = scene.Author(false);
        REQUIRE(!level.level.IsNull());
    }

    LitSpec corrupt = SpecOf(LitCId, 3);
    corrupt.corrupt = true;
    const LitSpec specs[] = {SpecOf(LitAId, 1), corrupt};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;

    const ObjectHandle missing = scene.Adopt(levels[0], LitMissingId);
    REQUIRE(!missing.IsNull());
    CHECK(!registry.IsRegistered(missing) && !registry.IsPending(missing));
    CHECK(logs.Unloadable() == 1u);

    // 상주한 텍스처를 조명 자료로 가리킨다 — AcquireResidentLease는 형을 보지 않으므로 등록부가
    // 본다.
    AssetLease texture;
    REQUIRE(scene.MakeResident(LitTextureIds[0], texture));
    const ObjectHandle residentWrong = scene.Adopt(levels[1], LitTextureIds[0]);
    REQUIRE(!residentWrong.IsNull());
    CHECK(!registry.IsRegistered(residentWrong));
    CHECK(logs.Unloadable() == 2u);

    // 상주하지 않은 텍스처 — 요청의 형 검사(TypeMismatch)가 준비 callback으로 온다.
    const ObjectHandle requestedWrong = scene.Adopt(levels[2], LitTextureIds[1]);
    REQUIRE(!requestedWrong.IsNull());
    CHECK(registry.IsPending(requestedWrong));
    REQUIRE(scene.rig.Settle());
    CHECK(!registry.IsRegistered(requestedWrong) && !registry.IsPending(requestedWrong));
    CHECK(logs.Unloadable() == 3u);

    // 손상 자료 — 형은 맞지만 Validate가 거른다(사본을 남기지 않는다).
    const ObjectHandle corrupted = scene.Adopt(levels[3], LitCId);
    REQUIRE(!corrupted.IsNull());
    REQUIRE(scene.rig.Settle());
    CHECK(!registry.IsRegistered(corrupted) && !registry.IsPending(corrupted));
    CHECK(!registry.FindInstance(LitKey(3), 0).IsFound());
    CHECK(logs.Unloadable() == 4u);

    const ObjectHandle unlit = scene.Adopt(levels[4], 0);
    REQUIRE(!unlit.IsNull());
    CHECK(!registry.IsRegistered(unlit) && !registry.IsPending(unlit));
    const LevelLightingRegistryStats stats = registry.Stats();
    CHECK(stats.registered == 0u && stats.pending == 0u && stats.failed == 4u);
    CHECK(logs.Unloadable() == 4u);
}

// Level 인스턴스: 주 자료가 올라 있으면 편입 때 Registered, 볼륨은 인스턴스 Guid 몫(주 Level 자료,
// isBase 거짓)이고 볼륨 몫이 없는 인스턴스도 알림을 받는다. 인스턴스가 남은 채 주 Level을 내리면
// 주와 인스턴스 모두 Unregistering이다. 인스턴스를 먼저 편입하고 주 자료가 늦게 오면 그때 둘 다
// Registered다. 자료가 둘일 때 하나를 내리면 인스턴스는 Unregistering 뒤 남은 자료로 Registered다.
TEST(StaticLightingWorld_RegistryNotifiesLevelInstances) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel body = scene.Author(false);
    const AuthoredLevel lateMain = scene.Author(true);
    REQUIRE(!mainSource.level.IsNull() && !body.level.IsNull() && !lateMain.level.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1, true), SpecOf(LitBId, 2, true)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    AssetLease resident;
    REQUIRE(scene.MakeResident(LitAId, resident));
    const ObjectHandle mainLevel = scene.Adopt(mainSource, LitAId, {}, true);
    REQUIRE(!mainLevel.IsNull());
    REQUIRE(changes.count == 1u);
    const ObjectHandle instance = scene.Adopt(body, 0, LitInstanceGuid);
    const ObjectHandle bare = scene.Adopt(body, 0, LitBareInstanceGuid);
    REQUIRE(!instance.IsNull() && !bare.IsNull());
    REQUIRE(changes.count == 3u);
    CHECK(changes.Has(1, instance, LevelLightingChange::Registered));
    CHECK(changes.Has(2, bare, LevelLightingChange::Registered));
    const VolumeLightmapFound volume = registry.FindVolume(instance);
    REQUIRE(volume.IsFound());
    CHECK(volume.level == instance && volume.dataLevel == mainLevel && !volume.isBase);
    CHECK(volume.entry->data.bounds.min.x == LitInstanceVolumeMark);
    CHECK(!registry.FindVolume(bare).IsFound());
    CHECK(!registry.IsRegistered(instance) && !registry.IsPending(instance));

    // 인스턴스가 남은 채 주 Level을 내린다.
    REQUIRE(scene.world->DestroyLevel(mainLevel));
    REQUIRE(changes.count == 6u);
    CHECK(changes.Has(3, mainLevel, LevelLightingChange::Unregistering));
    CHECK(changes.Has(4, instance, LevelLightingChange::Unregistering));
    CHECK(changes.Has(5, bare, LevelLightingChange::Unregistering));
    CHECK(!registry.FindVolume(instance).IsFound());

    // 인스턴스는 이미 있고 주 자료가 늦게 온다.
    const ObjectHandle late = scene.Adopt(lateMain, LitBId, {}, false);
    REQUIRE(!late.IsNull());
    CHECK(changes.count == 6u);
    REQUIRE(scene.rig.Settle());
    REQUIRE(changes.count == 9u);
    CHECK(changes.Has(6, late, LevelLightingChange::Registered));
    CHECK(changes.Has(7, instance, LevelLightingChange::Registered));
    CHECK(changes.Has(8, bare, LevelLightingChange::Registered));
    const VolumeLightmapFound lateVolume = registry.FindVolume(instance);
    CHECK(lateVolume.IsFound() && lateVolume.dataLevel == late);

    // 인스턴스 Level만 내린다.
    REQUIRE(scene.world->DestroyLevel(bare));
    REQUIRE(changes.count == 10u);
    CHECK(changes.Has(9, bare, LevelLightingChange::Unregistering));
    CHECK(registry.IsRegistered(late));

    // 자료 A를 다시 올린다(상주 — 바로). 인스턴스 볼륨은 먼저 올린 B 것이다.
    const ObjectHandle again = scene.Adopt(mainSource, LitAId, {}, false);
    REQUIRE(!again.IsNull());
    REQUIRE(changes.count == 12u);
    CHECK(changes.Has(10, again, LevelLightingChange::Registered));
    CHECK(changes.Has(11, instance, LevelLightingChange::Registered));
    CHECK(registry.FindVolume(instance).dataLevel == late);

    // B를 내리면 인스턴스는 Unregistering 뒤 A로 다시 Registered다.
    REQUIRE(scene.world->DestroyLevel(late));
    REQUIRE(changes.count == 15u);
    CHECK(changes.Has(12, late, LevelLightingChange::Unregistering));
    CHECK(changes.Has(13, instance, LevelLightingChange::Unregistering));
    CHECK(changes.Has(14, instance, LevelLightingChange::Registered));
    const VolumeLightmapFound remaining = registry.FindVolume(instance);
    CHECK(remaining.IsFound() && remaining.dataLevel == again);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 겹치는 키: Warning은 Level마다 한 번이고 먼저 올린 자료가 이긴다. 먼저 올린 쪽이 빠지면 뒤 자료가
// 드러난다.
TEST(StaticLightingWorld_RegistryDuplicateKeysFirstWins) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle levelA = scene.Adopt(first, LitAId);
    REQUIRE(scene.rig.Settle());
    const ObjectHandle levelB = scene.Adopt(second, LitBId);
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(levelA) && registry.IsRegistered(levelB));
    CHECK(logs.Duplicates() == 1u);
    CHECK(registry.Stats().duplicateWarnings == 1u);
    CHECK(registry.FindInstance(LitKey(1), 0).level == levelA);
    CHECK(registry.FindLight(LitKey(0x101)).level == levelA);
    REQUIRE(scene.world->DestroyLevel(levelA));
    CHECK(registry.FindInstance(LitKey(1), 0).level == levelB);
    CHECK(logs.Duplicates() == 1u);
}

// 묶이지 않은 등록부는 편입한 Level을 기다림에 두고 BindManager가 요청한다(기다리던 Level을 내리면
// 기다림에서 빠진다). 같은 manager는 성공, 다른 manager는 AlreadyExists다.
TEST(StaticLightingWorld_RegistryBindsLate) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const AuthoredLevel dropped = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    CHECK(registry.Manager() == nullptr);
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(!level.IsNull());
    const ObjectHandle droppedLevel = scene.Adopt(dropped, LitAId);
    REQUIRE(!droppedLevel.IsNull());
    CHECK(registry.IsPending(level) && registry.IsPending(droppedLevel));
    CHECK(registry.Stats().pending == 2u);
    REQUIRE(scene.world->DestroyLevel(droppedLevel));
    CHECK(!registry.IsPending(droppedLevel));
    CHECK(registry.Stats().pending == 1u);
    REQUIRE(registry.BindManager(*scene.rig.manager));
    REQUIRE(scene.rig.Settle());
    CHECK(registry.IsRegistered(level));
    CHECK(registry.BindManager(*scene.rig.manager));

    asset_test::ManagerRig other(env);
    other.scene.Add(LitCId);
    REQUIRE(other.Cook() && other.Start());
    CHECK(registry.BindManager(*other.manager).Error() == ErrorCode::AlreadyExists);
}

// 엔진 AssetManager가 없는 편집 World는 바깥 조회 창의 AssetManager에 묶인다.
TEST(StaticLightingWorld_RegistryBindsOuterManager) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(false, true));
    CHECK(scene.registry->Manager() == scene.rig.manager.Get());
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.registry->IsRegistered(level));
}

// 다시 구운 자료: 옛 판을 쥔 곳이 있는 동안 미구움으로 기다리고, 모두 놓으면 새로 읽는다. 기다리는
// 중 또 바뀌면 마지막 것을 읽는다.
TEST(StaticLightingWorld_RegistryReloadsRebakedData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel body = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1, true), SpecOf(LitBId, 2, true)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    World& world = *scene.world;
    const ObjectHandle level = scene.Adopt(mainSource, LitAId, {}, true);
    const ObjectHandle instance = scene.Adopt(body, 0, LitInstanceGuid);
    REQUIRE((!level.IsNull() && !instance.IsNull()));
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    // 인스턴스 Level이 드나드는 것은 알리지만, 이미 있는 객체의 답은 그대로라 번호는 오르지 않는다.
    const uint64 revision = registry.ChangeRevision();
    const ObjectHandle joined = scene.Adopt(body, 0, LitBareInstanceGuid);
    REQUIRE((!joined.IsNull() && changes.count == 1u));
    CHECK(changes.Has(0, joined, LevelLightingChange::Registered));
    REQUIRE((world.DestroyLevel(joined) && changes.count == 2u));
    CHECK(registry.ChangeRevision() == revision);
    changes.count = 0;

    // 같은 id를 다른 곳도 쥐고 있다.
    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    REQUIRE(world.SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(changes.count == 2u);
    CHECK(changes.Has(0, level, LevelLightingChange::Unregistering));
    CHECK(changes.Has(1, instance, LevelLightingChange::Unregistering));
    CHECK((registry.IsPending(level) && registry.Stats().draining == 1u));
    CHECK((registry.Stats().pending == 1u && registry.Stats().registered == 0u));
    CHECK(!registry.FindInstance(LitKey(1), 0).IsFound());
    REQUIRE(scene.rig.Settle());
    CHECK((registry.IsPending(level) && registry.Stats().draining == 1u));
    other = AssetLease();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    CHECK((registry.Stats().pending == 0u && registry.Stats().draining == 0u));
    CHECK(registry.FindInstance(LitKey(1), 0).level == level);
    REQUIRE(changes.count == 4u);
    CHECK(changes.Has(2, level, LevelLightingChange::Registered));
    CHECK(changes.Has(3, instance, LevelLightingChange::Registered));

    // 기다리는 중에 다른 자료로 바뀐다. 앞의 기다림은 버려진다.
    REQUIRE(scene.MakeResident(LitAId, other));
    REQUIRE(world.SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(world.SetLevelLightingData(level, FixedId(LitBId)));
    CHECK((registry.IsPending(level) && registry.Stats().draining == 0u));
    const uint64 stale = registry.Stats().staleNotices;
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    CHECK(registry.FindInstance(LitKey(2), 0).IsFound());
    other = AssetLease();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.rig.Settle());
    CHECK(registry.Stats().staleNotices == stale + 1);
    CHECK((registry.IsRegistered(level) && !registry.FindInstance(LitKey(1), 0).IsFound()));

    // 기다리는 중에 Level이 내려간다.
    REQUIRE(scene.MakeResident(LitBId, other));
    REQUIRE(world.SetLevelLightingData(level, FixedId(LitBId)));
    REQUIRE(registry.Stats().draining == 1u);
    REQUIRE(world.DestroyLevel(level));
    const LevelLightingRegistryStats stats = registry.Stats();
    CHECK((stats.pending == 0u && stats.draining == 0u && stats.registered == 0u));
    other = AssetLease();
    REQUIRE(scene.rig.Settle());
    CHECK(!registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK((registry.Stats().failed == 0u && logs.Unloadable() == 0u));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

#if ROCKS_WITH_EDITOR_DATA
// 편집기는 올린 자료의 publishId로 옆의 파일을 견준다(14.19.6절). 쿠킹한 패키지에서 읽은 값이다.
// 올리지 않은 자료의 것은 주지 않는다.
TEST(StaticLightingWorld_RegistryTellsThePublishId) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(true);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    const ObjectHandle level = scene.Adopt(source, LitAId, {}, true);
    LevelLightingRegistry& registry = *scene.registry;
    CHECK(registry.RegisteredPublishId(level) == Guid{});
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    CHECK(registry.RegisteredPublishId(level) == LitPublishId(LitAId));
    CHECK(registry.RegisteredPublishId(ObjectHandle{}) == Guid{});
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    CHECK(registry.RegisteredPublishId(level) == Guid{});
}
#endif

// 같은 자료를 다시 구우면 옛 atlas 텍스처가 모두 내려갈 때까지 기다린다. 텍스처 하나만 다른 곳이
// 쥐고 있어도 새 자료가 옛 텍스처와 함께 읽히기 때문이다. 새로 올린 자료는 판 번호가 다르다.
TEST(StaticLightingWorld_RegistryWaitsForStaleTextures) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(true);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    CHECK(registry.ChangeRevision() == 0u);
    const ObjectHandle level = scene.Adopt(source, LitAId, {}, true);
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    const uint64 firstSerial = registry.FindInstance(LitKey(1), 0).serial;
    const uint64 firstRevision = registry.ChangeRevision();
    CHECK((firstSerial != 0u && firstRevision != 0u));
    CHECK(registry.FindLight(LitKey(0x101)).serial == firstSerial);
    usize visited = 0;
    registry.ForEachRegistered([&](ObjectHandle found, uint64 serial,
                                   Span<const LightingAtlasTextures> atlases,
                                   bool isCell) noexcept {
        ++visited;
        CHECK((found == level && serial == firstSerial && !isCell));
        CHECK((atlases.Size() == 1u && atlases[0].staticShadow == FixedId(LitTextureIds[3])));
    });
    CHECK(visited == 1u);

    // 렌더 캐시가 그림자 텍스처 하나를 아직 쥐고 있는 것과 같다.
    AssetLease texture;
    REQUIRE(scene.MakeResident(LitTextureIds[3], texture));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    CHECK(registry.ChangeRevision() > firstRevision);
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    CHECK((registry.IsPending(level) && registry.Stats().draining == 1u));
    CHECK((scene.rig.manager->IsReplaceable(FixedId(LitAId)).Value()));
    texture = AssetLease();
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    REQUIRE(registry.IsRegistered(level));
    CHECK(registry.FindInstance(LitKey(1), 0).serial > firstSerial);
    CHECK((registry.Stats().pending == 0u && registry.Stats().draining == 0u));
}

// 옛 판이 내려가기를 기다리는 자료를 새로 쓰는 Level은 상주한 옛 판을 올리지 않고 함께 기다린다.
TEST(StaticLightingWorld_RegistryJoinsPendingReload) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(first, LitAId);
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(registry.Stats().draining == 1u);

    // 기다리던 Level이 내려가도 옛 판은 남아 있다.
    REQUIRE(scene.world->DestroyLevel(level));
    const ObjectHandle again = scene.Adopt(second, LitAId);
    REQUIRE(!again.IsNull());
    CHECK((registry.IsPending(again) && registry.Stats().draining == 1u));
    other = AssetLease();
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    CHECK((registry.IsRegistered(again) && registry.Stats().pending == 0u));
}

// 요청한 자료가 오기 전에 다시 구우면 그 요청은 버린다. 묶이기 전에 다시 구웠으면 묶일 때 상주한 옛
// 판을 쓰지 않는다.
TEST(StaticLightingWorld_RegistryReloadsBeforeReady) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    CHECK((registry.IsPending(level) && registry.Stats().draining == 0u));
    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    REQUIRE(registry.BindManager(*scene.rig.manager));
    CHECK((registry.IsPending(level) && registry.Stats().draining == 1u));
    other = AssetLease();
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    REQUIRE(registry.IsRegistered(level));

    // 요청 중이다.
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE((registry.IsPending(level) && registry.Stats().draining == 0u));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    CHECK((registry.IsPending(level) && registry.Stats().pending == 1u));
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    CHECK((registry.IsRegistered(level) && registry.Stats().registered == 1u));
    CHECK((registry.Stats().pending == 0u && registry.Stats().draining == 0u));
    CHECK(registry.Stats().failed == 0u);
}

// 자료를 비우면 구운 조명이 없어지고, 처음 구운 Level에는 새로 생긴다. 기다리는 중 World가 닫혀도
// 늦은 callback은 등록부에 닿지 않는다.
TEST(StaticLightingWorld_RegistryAddsAndRemovesData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(authored, 0);
    REQUIRE(!level.IsNull());
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    // 아무도 쥐지 않은 자료는 기다리지 않는다.
    CHECK((registry.IsPending(level) && registry.Stats().draining == 0u));
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    CHECK((!registry.IsRegistered(level) && !registry.IsPending(level)));

    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(registry.Stats().draining == 1u);
    REQUIRE(scene.world->Shutdown());
    scene.world.Reset();
    other = AssetLease();
    REQUIRE(scene.rig.Settle());
    AssetManagerSnapshot snapshot(env.allocator);
    REQUIRE(scene.rig.manager->Describe(snapshot));
    CHECK(snapshot.liveLeases == 0u);
}

// 스트리밍 셀은 주 Level의 자료를 쓴다(Docs/Design/WorldStreaming 4.10·5.4절).
TEST(StaticLightingWorld_RegistryServesStreamingCells) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel cellSource = scene.Author(false);
    LitSpec specs[] = {SpecOf(LitAId, 1)};
    specs[0].instanceKey = scene.AuthoredKey(cellSource);
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    const ObjectHandle mainLevel = scene.Adopt(mainSource, LitAId, {}, true, MapAsset);
    const ObjectHandle cell = scene.Adopt(cellSource, 0, {}, false, MapAsset, 0);
    REQUIRE((!mainLevel.IsNull() && !cell.IsNull()));
    CHECK((changes.count == 0u && !registry.FindVolume(cell).IsFound()));
    REQUIRE(scene.rig.Settle());
    REQUIRE(changes.count == 2u);
    CHECK(changes.Has(0, mainLevel, LevelLightingChange::Registered));
    CHECK(changes.Has(1, cell, LevelLightingChange::Registered));
    CHECK((!registry.IsRegistered(cell) && !registry.IsPending(cell)));

    // 셀의 물체도 키로 찾아진다.
    const ObjectHandle component = scene.ComponentOf(cell);
    REQUIRE(!component.IsNull());
    CHECK(registry.FindValidInstance(component, 0).level == mainLevel);
    const VolumeLightmapFound volume = registry.FindVolume(cell);
    REQUIRE(volume.IsFound());
    CHECK((volume.level == cell && volume.dataLevel == mainLevel && !volume.isBase));
    CHECK(volume.entry == registry.FindVolume(mainLevel).entry);
    uint32 visited = 0;
    registry.ForEachVolume([&](const VolumeLightmapFound& found) noexcept {
        ++visited;
        CHECK(found.level == mainLevel);
    });
    CHECK(visited == 1);

    REQUIRE(scene.world->DestroyLevel(cell));
    REQUIRE(changes.count == 3u);
    CHECK(changes.Has(2, cell, LevelLightingChange::Unregistering));
    CHECK(registry.IsRegistered(mainLevel));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 쿠킹한 스트리밍 레벨: 주 Level과 셀이 몫을 가지고 온다. 셀은 자기 몫, 주 몫 순으로 찾고, 셀이
// 들고 나면 그 셀에만 한 번씩 알린다. 벽돌이 없는 셀의 볼륨은 주 Level의 것이다.
TEST(StaticLightingWorld_RegistryUsesCellParts) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr AssetId MainTexture{Guid{0x7e, 1}};
    constexpr AssetId CellTexture{Guid{0x7e, 2}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel litSource = scene.Author(false);
    const AuthoredLevel bareSource = scene.Author(false);
    REQUIRE(scene.Cook({}));
    // 몫을 올리는 데는 AssetManager가 필요 없다.
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    // 주 몫에는 셀에 나뉘지 않은 물체의 항목도 있다.
    const LightBakeKey litKey = scene.AuthoredKey(litSource);
    const LightBakeKey bareKey = scene.AuthoredKey(bareSource);
    const LightBakeKey mainKeys[] = {scene.AuthoredKey(mainSource), bareKey};
    const LightBakeKey cellKeys[] = {litKey};
    auto mainPart = scene.MakePart(mainKeys, MainTexture, true);
    auto cellPart = scene.MakePart(cellKeys, CellTexture, false);
    REQUIRE((mainPart && cellPart));
    const ObjectHandle mainLevel =
        scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell, Move(mainPart));
    REQUIRE((!mainLevel.IsNull() && changes.count == 1u));
    CHECK(changes.Has(0, mainLevel, LevelLightingChange::Registered));
    CHECK((registry.IsRegistered(mainLevel) && registry.Stats().pending == 0u));

    const uint64 mainRevision = registry.ChangeRevision();
    CHECK((mainRevision != 0u && registry.CellRevision() == 0u));
    constexpr uint32 Rounds = 3;
    usize expected = 1;
    for (uint32 round = 0; round < Rounds; ++round) {
        changes.count = 0;
        expected = 0;
        const ObjectHandle lit = scene.Adopt(litSource, 0, {}, false, MapAsset, 0, cellPart);
        REQUIRE(!lit.IsNull());
        REQUIRE(changes.count == ++expected);
        CHECK(changes.Has(0, lit, LevelLightingChange::Registered));
        const ObjectHandle bare = scene.Adopt(bareSource, 0, {}, false, MapAsset, 1);
        REQUIRE(!bare.IsNull());
        REQUIRE(changes.count == ++expected);
        CHECK(changes.Has(1, bare, LevelLightingChange::Registered));
        CHECK((registry.IsRegistered(lit) && !registry.IsRegistered(bare)));
        CHECK(registry.Stats().registered == 2u);

        const LightmapInstanceFound own = registry.FindValidInstance(scene.ComponentOf(lit), 0);
        REQUIRE((own.IsFound() && own.atlas != nullptr && own.lease != nullptr));
        CHECK((own.level == lit && own.atlas->hqCoefficients == CellTexture));
        // 찾기에 쓰는 값으로 고쳐 읽었다.
        CHECK(own.entry->scaleVectors[2].x >= 0.0f);
        // 몫을 가진 셀만 센다. 렌더러는 쿠킹한 몫의 atlas도 이 방문으로 잡는다.
        const uint64 cellRevision = registry.CellRevision();
        CHECK(cellRevision == 2u * round + 1u);
        uint32 cells = 0;
        registry.ForEachRegistered([&](ObjectHandle found, uint64 serial,
                                       Span<const LightingAtlasTextures> atlases,
                                       bool isCell) noexcept {
            REQUIRE(atlases.Size() == 1u);
            cells += isCell ? 1 : 0;
            CHECK((found == (isCell ? lit : mainLevel) && (serial == own.serial) == isCell &&
                   atlases[0].hqCoefficients == (isCell ? CellTexture : MainTexture)));
        });
        CHECK(cells == 1u);
        const LightmapInstanceFound shared = registry.FindValidInstance(scene.ComponentOf(bare), 0);
        REQUIRE((shared.IsFound() && shared.atlas != nullptr));
        CHECK((shared.level == mainLevel && shared.atlas->hqCoefficients == MainTexture));
        CHECK(registry.FindLight(LitKey(0x101)).level == mainLevel);

        const VolumeLightmapFound base = registry.FindVolume(mainLevel);
        REQUIRE((base.IsFound() && base.isBase));
        for (const ObjectHandle cell : {lit, bare}) {
            const VolumeLightmapFound volume = registry.FindVolume(cell);
            CHECK((volume.level == cell && volume.dataLevel == mainLevel && !volume.isBase &&
                   volume.entry == base.entry));
        }

        uint32 visited = 0;
        registry.ForEachVolume([&](const VolumeLightmapFound& found) noexcept {
            ++visited;
            CHECK(found.level == mainLevel);
        });
        CHECK(visited == 1);

        REQUIRE(scene.world->DestroyLevel(lit));
        REQUIRE(changes.count == ++expected);
        CHECK(changes.Has(2, lit, LevelLightingChange::Unregistering));
        CHECK((!registry.FindInstance(litKey, 0).IsFound() && !registry.IsRegistered(lit)));
        CHECK((registry.CellRevision() == cellRevision + 1u &&
               registry.ChangeRevision() == mainRevision));
        REQUIRE(scene.world->DestroyLevel(bare));
        REQUIRE(changes.count == ++expected);
        CHECK(changes.Has(3, bare, LevelLightingChange::Unregistering));
        REQUIRE(scene.world->Settle());
        CHECK(registry.Stats().registered == 1u);
    }

    CHECK((logs.Duplicates() == 0u && logs.Unusable() == 0u && logs.Unloadable() == 0u));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 볼륨의 고운 벽돌이 든 셀은 자기 볼륨을 갖는다. 셀이 들고 나면 볼륨의 번호만 오르고, 앞에 받은
// 열쇠로는 내려간 볼륨을 찾지 못한다.
TEST(StaticLightingWorld_RegistryServesCellVolumes) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr AssetId Texture{Guid{0x7e, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel brickSource = scene.Author(false);
    const AuthoredLevel bareSource = scene.Author(false);
    REQUIRE(scene.Cook({}));
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    const LightBakeKey mainKeys[] = {scene.AuthoredKey(mainSource)};
    const LightBakeKey brickKeys[] = {scene.AuthoredKey(brickSource)};
    const LightBakeKey bareKeys[] = {scene.AuthoredKey(bareSource)};
    auto mainPart = scene.MakePart(mainKeys, Texture, true);
    auto brickPart = scene.MakePart(brickKeys, Texture, false, true);
    auto barePart = scene.MakePart(bareKeys, Texture, false);
    REQUIRE((mainPart && brickPart && barePart));
    const ObjectHandle mainLevel =
        scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell, Move(mainPart));
    REQUIRE(!mainLevel.IsNull());
    const VolumeLightmapFound base = registry.FindVolume(mainLevel);
    REQUIRE((base.IsFound() && base.isBase && !base.isCell && base.packed == nullptr));
    CHECK(registry.FindVolume(base.Key()).entry == base.entry);

    const uint64 changeRevision = registry.ChangeRevision();
    VolumeLightmapKey lastKey;
    for (uint32 round = 0; round < 2; ++round) {
        uint64 revision = registry.VolumeRevision();
        const ObjectHandle bare = scene.Adopt(bareSource, 0, {}, false, MapAsset, 1, barePart);
        REQUIRE(!bare.IsNull());
        CHECK(registry.VolumeRevision() == revision);
        const ObjectHandle bricks = scene.Adopt(brickSource, 0, {}, false, MapAsset, 0, brickPart);
        REQUIRE(!bricks.IsNull());
        CHECK(registry.VolumeRevision() > revision);

        const VolumeLightmapFound shared = registry.FindVolume(bare);
        REQUIRE(shared.IsFound());
        CHECK((shared.entry == base.entry && shared.level == bare && !shared.isCell));
        const VolumeLightmapFound own = registry.FindValidVolume(bricks);
        REQUIRE((own.IsFound() && own.isCell && !own.isBase && own.packed != nullptr));
        CHECK((own.level == bricks && own.dataLevel == bricks && own.lease != nullptr));
        CHECK((own.packed->bulkId == LitPackedBulkId && own.entry != base.entry));

        // 벽돌이 없는 셀은 주 Level과 같은 볼륨이라 나오지 않는다.
        uint32 visited = 0;
        registry.ForEachVolume([&](const VolumeLightmapFound& found) noexcept {
            CHECK(found.Key() == (visited == 0 ? base.Key() : own.Key()));
            ++visited;
        });
        CHECK(visited == 2u);

        // 다시 편입한 셀은 새 볼륨이다.
        const VolumeLightmapKey key = own.Key();
        CHECK(registry.FindValidVolume(key).entry == own.entry);
        CHECK((round == 0 || !registry.FindVolume(lastKey).IsFound()));
        lastKey = key;

        revision = registry.VolumeRevision();
        REQUIRE((scene.world->DestroyLevel(bricks) && scene.world->DestroyLevel(bare)));
        REQUIRE(scene.world->Settle());
        CHECK(registry.VolumeRevision() > revision);
        CHECK((!registry.FindVolume(key).IsFound() && registry.FindVolume(base.Key()).IsFound()));
    }

    CHECK(registry.ChangeRevision() == changeRevision);
}

// 주 Level에 합친 레벨 인스턴스의 볼륨은 알려 준 것만 주 Level의 조각으로 나온다.
TEST(StaticLightingWorld_RegistryServesEmbeddedInstances) {
    constexpr AssetId Texture{Guid{0x7e, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    REQUIRE(scene.Cook({}));
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    const LightBakeKey keys[] = {scene.AuthoredKey(mainSource)};
    auto part = scene.MakePart(keys, Texture, true, true);
    REQUIRE(part);
    // 주 Level보다 먼저 알려도 된다. 볼륨이 없는 인스턴스는 나오지 않는다.
    const Guid embedded[] = {LitBareInstanceGuid, LitInstanceGuid};
    REQUIRE(registry.SetEmbeddedInstances(embedded));
    CHECK(registry.EmbeddedInstances().Size() == 2u);
    const ObjectHandle mainLevel =
        scene.Adopt(mainSource, 0, {}, true, {}, NoStreamingCell, Move(part));
    REQUIRE(!mainLevel.IsNull());

    VolumeLightmapFound found[2];
    uint32 visited = 0;
    registry.ForEachVolume([&](const VolumeLightmapFound& volume) noexcept {
        if (visited < 2) {
            found[visited] = volume;
        }

        ++visited;
    });
    REQUIRE(visited == 2u);
    CHECK((found[0].isBase && found[0].entry->data.bounds.min.x == LitOwnVolumeMark));
    CHECK((!found[1].isBase && !found[1].isCell && found[1].level == mainLevel));
    CHECK(found[1].entry->data.bounds.min.x == LitInstanceVolumeMark);
    const VolumeLightmapKey key = found[1].Key();
    CHECK((!(key == found[0].Key()) && registry.FindValidVolume(key).entry == found[1].entry));

    const uint64 revision = registry.VolumeRevision();
    REQUIRE(registry.SetEmbeddedInstances({}));
    CHECK((registry.VolumeRevision() > revision && !registry.FindVolume(key).IsFound()));
    CHECK(registry.FindVolume(found[0].Key()).IsFound());
}

// 같은 키가 여러 몫에 있으면 자기 Level의 것이 먼저다. 겹침은 주 몫과 견줄 때만 알린다.
TEST(StaticLightingWorld_RegistryPrefersOwnPart) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr AssetId MainTexture{Guid{0x7e, 1}};
    constexpr AssetId OtherTexture{Guid{0x7e, 2}};
    constexpr AssetId OwnTexture{Guid{0x7e, 3}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel otherSource = scene.Author(false);
    const AuthoredLevel ownSource = scene.Author(false);
    REQUIRE((scene.Cook({}) && scene.MakeWorld(false)));
    LevelLightingRegistry& registry = *scene.registry;
    const LightBakeKey ownKey = scene.AuthoredKey(ownSource);
    const LightBakeKey keys[] = {ownKey};
    for (const bool isInMain : {false, true}) {
        const LightBakeKey mainKeys[] = {isInMain ? ownKey : scene.AuthoredKey(mainSource)};
        const ObjectHandle mainLevel =
            scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell,
                        scene.MakePart(mainKeys, MainTexture, true));
        const ObjectHandle other = scene.Adopt(otherSource, 0, {}, false, MapAsset, 0,
                                               scene.MakePart(keys, OtherTexture, false));
        const ObjectHandle own = scene.Adopt(ownSource, 0, {}, false, MapAsset, 1,
                                             scene.MakePart(keys, OwnTexture, false));
        REQUIRE((!mainLevel.IsNull() && !other.IsNull() && !own.IsNull()));
        const LightmapInstanceFound found = registry.FindValidInstance(scene.ComponentOf(own), 0);
        CHECK((found.level == own && found.atlas != nullptr &&
               found.atlas->hqCoefficients == OwnTexture));
        CHECK(logs.Duplicates() == (isInMain ? 2u : 0u));

        // 자기 몫이 없으면 주 Level에서만 찾는다. 다른 셀의 몫은 키로 찾을 때만 본다.
        REQUIRE((scene.world->DestroyLevel(own) && scene.world->Settle()));
        const ObjectHandle bare = scene.Adopt(ownSource, 0, {}, false, MapAsset, 1);
        REQUIRE(!bare.IsNull());
        CHECK(registry.FindValidInstance(scene.ComponentOf(bare), 0).level ==
              (isInMain ? mainLevel : ObjectHandle{}));
        CHECK(registry.FindInstance(ownKey, 0).IsFound());
        REQUIRE((scene.world->DestroyLevel(bare) && scene.world->DestroyLevel(other) &&
                 scene.world->DestroyLevel(mainLevel) && scene.world->Settle()));
        CHECK(registry.Stats().registered == 0u);
    }
}

// 등록부가 모르는 타입의 결과는 알리고 쓰지 않는다. 셀은 주 Level의 결과로 그대로 그린다.
TEST(StaticLightingWorld_RegistryRefusesUnknownPayload) {
    class UnknownPayload final : public LevelLightingPayload {
    public:
        const void* PayloadType() const noexcept override {
            return this;
        }
    };

    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr AssetId MainTexture{Guid{0x7e, 1}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel cellSource = scene.Author(false);
    REQUIRE((scene.Cook({}) && scene.MakeWorld(false)));
    LevelLightingRegistry& registry = *scene.registry;
    auto unknown = SharedPtr<UnknownPayload>::TryMake(env.allocator);
    REQUIRE(unknown);
    const ObjectHandle plain = scene.Adopt(cellSource, 0, {}, false, {}, NoStreamingCell,
                                           SharedPtr<const LevelLightingPayload>(unknown.Value()));
    REQUIRE(!plain.IsNull());
    CHECK((!registry.IsRegistered(plain) && !registry.IsPending(plain)));
    CHECK((logs.Unusable() == 1u && registry.Stats().failed == 1u));

    const LightBakeKey keys[] = {scene.AuthoredKey(cellSource)};
    const ObjectHandle mainLevel = scene.Adopt(mainSource, 0, {}, true, MapAsset, NoStreamingCell,
                                               scene.MakePart(keys, MainTexture, true));
    REQUIRE((!mainLevel.IsNull() && scene.world->DestroyLevel(plain) && scene.world->Settle()));
    const ObjectHandle cell = scene.Adopt(cellSource, 0, {}, false, MapAsset, 0,
                                          SharedPtr<const LevelLightingPayload>(unknown.Value()));
    REQUIRE(!cell.IsNull());
    CHECK((logs.Unusable() == 2u && !registry.IsRegistered(cell)));
    CHECK(registry.FindValidInstance(scene.ComponentOf(cell), 0).level == mainLevel);
}

// 내린 뒤 온 Cancelled와 World 종료 뒤 온 callback은 버린다(Warning 없음).
TEST(StaticLightingWorld_RegistryDropsStaleCallbacks) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(first, LitAId);
    REQUIRE(registry.IsPending(level));
    REQUIRE(scene.world->DestroyLevel(level));
    CHECK(registry.Stats().pending == 0u);
    REQUIRE(scene.rig.Settle());
    CHECK(logs.Unloadable() == 0u);
    CHECK(registry.Stats().staleNotices == 1u);
    CHECK(registry.Stats().failed == 0u);

    // World를 닫은 뒤 온 callback은 등록부(이미 파괴)에 닿지 않고 받은 것을 놓기만 한다 — 닿으면
    // 해제된 등록부를 쓴다. 놓친 lease가 없다.
    const ObjectHandle pending = scene.Adopt(second, LitBId);
    REQUIRE(registry.IsPending(pending));
    REQUIRE(scene.world->Shutdown());
    scene.world.Reset();
    REQUIRE(scene.rig.Settle());
    CHECK(logs.Unloadable() == 0u);
    AssetManagerSnapshot snapshot(env.allocator);
    REQUIRE(scene.rig.manager->Describe(snapshot));
    CHECK(snapshot.liveLeases == 0u);
}

// Initialize는 이미 편입된 Level을 훑어 맡고, 파괴 대기 Level(Removing이 지났다)은 건너뛴다.
TEST(StaticLightingWorld_RegistryInitializeScansAdoptedLevels) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel kept = scene.Author(false);
    const AuthoredLevel removed = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    const ObjectHandle keptLevel = scene.Adopt(kept, LitAId);
    const ObjectHandle removedLevel = scene.Adopt(removed, LitBId);
    REQUIRE(!keptLevel.IsNull() && !removedLevel.IsNull());
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.world->DestroyLevel(removedLevel));
    auto pending = scene.world->IsLevelPendingDestroy(removedLevel);
    REQUIRE(pending && pending.Value());

    // 늦게 만든 등록부다(엔진 AssetManager가 없어 묶이기를 기다린다).
    LevelLightingRegistry late(env.allocator);
    REQUIRE(late.Initialize(*scene.world));
    CHECK(late.IsPending(keptLevel));
    CHECK(!late.IsPending(removedLevel) && !late.IsRegistered(removedLevel));
    CHECK(late.Stats().pending == 1u);
    // 첫 등록부가 쥔 lease로 A가 상주한다 — 묶으면 바로 올라간다.
    REQUIRE(late.BindManager(*scene.rig.manager));
    CHECK(late.IsRegistered(keptLevel));
    CHECK(late.FindInstance(LitKey(1), 0).level == keptLevel);
    CHECK(!late.FindInstance(LitKey(2), 0).IsFound());
    const LevelLightingRegistryStats stats = late.Stats();
    CHECK(stats.registered == 1u && stats.pending == 0u && stats.failed == 0u);
    late.Deinitialize(*scene.world);
    CHECK(late.Stats().registered == 0u);
}

// 사본은 반사 칸마다 원본과 같다(SameValue — 자료 타입에 칸을 더해도 비교가 따라간다). 편집 데이터
// 칸도 본다. 칸 하나만 달라도 다르다(비교가 칸을 실제로 본다).
TEST(StaticLightingWorld_RegistryCopiesEveryField) {
    SystemAllocator allocator;
    LightmapInstanceEntry source(allocator);
    source.key = LitKey(7);
    source.lod = 2;
    source.atlas = 1;
    source.lightmapCoordinateScaleBias = Vec4(0.5f, 0.25f, 0.125f, 0.0625f);
    source.shadowmapCoordinateScaleBias = Vec4(0.75f, 0.5f, 0.25f, 0.125f);
    for (usize index = 0; index < LightmapCoefficientCount; ++index) {
        const float value = static_cast<float>(index + 1);
        source.scaleVectors[index] = Vec4(value, value * 2.0f, value * 3.0f, value * 4.0f);
        source.addVectors[index] = Vec4(-value, value * 0.5f, 0.0f, 1.0f);
    }

    source.shadowChannelMask = 0x5;
    source.invUniformPenumbraSize = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    REQUIRE(source.irrelevantLights.TryPushBack(LitKey(0x31)));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(source.relevantStaticLights.TryPushBack(LitKey(0x32)));
    source.inputFingerprint = 0xF1F2;
#endif
    LightmapInstanceEntry copy(allocator);
    REQUIRE(CopyLightmapInstanceEntry(copy, source));
    CHECK(detail::SameValue(copy, source));
    copy.shadowChannelMask = 0x6;
    CHECK(!detail::SameValue(copy, source));

    VolumeLightmapEntry volume(allocator);
    volume.levelInstance = LitInstanceGuid;
    VolumeLightmapData& data = volume.data;
    data.bounds.min = Vec3d(-1.0, -2.0, -3.0);
    data.bounds.max = Vec3d(4.0, 5.0, 6.0);
    data.indirectionDimensions = IntVec3(4, 4, 2);
    data.brickSize = 4;
    data.brickDataDimensions = IntVec3(10, 5, 5);
    data.indirection.pixelFormat = 1;
    data.ambientVector.pixelFormat = 2;
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        data.shCoefficients[index].pixelFormat = static_cast<uint8>(3 + index);
    }

    data.skyBentNormal.pixelFormat = 20;
    data.directionalLightShadowing.pixelFormat = 21;
    REQUIRE(data.subLevelBrickPositions.TryPushBack(IntVec3(1, 2, 3)));
    REQUIRE(data.indirectionOriginalValues.TryPushBack(0xABCDu));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(data.includedStaticLights.TryPushBack(LitKey(0x33)));
#endif
    VolumeLightmapEntry volumeCopy(allocator);
    REQUIRE(CopyVolumeLightmapEntry(volumeCopy, volume));
    CHECK(detail::SameValue(volumeCopy, volume));
    volumeCopy.data.brickSize = 8;
    CHECK(!detail::SameValue(volumeCopy, volume));
}

// 바뀜 listener 규칙: null InvalidArgument, 같은 쌍 AlreadyExists, 없는 쌍 NotFound(알림 안 Busy는
// 앞 시험).
TEST(StaticLightingWorld_RegistryChangeListenerRules) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    CHECK(registry.AddChangeListener(nullptr, &changes).Error() == ErrorCode::InvalidArgument);
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    CHECK(registry.AddChangeListener(&ChangeRecord::Record, &changes).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
    CHECK(registry.RemoveChangeListener(&ChangeRecord::Record, &changes).Error() ==
          ErrorCode::NotFound);
}

// 결과 lease로 패키지 안 bulk(깊이 맵)를 읽는다(AssetManager::With 안 Package::BulkBytes). sidecar
// 전용 OpenStreamedBulk는 패키지 안 bulk에 Unsupported다.
TEST(StaticLightingWorld_RegistryLeaseReadsPackageBulk) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.registry->IsRegistered(level));
    const LightBakeLightFound light = scene.registry->FindLight(LitKey(0x101));
    REQUIRE(light.IsFound() && light.lease != nullptr);
    AssetManager& manager = *scene.rig.manager;
    bool same = false;
    REQUIRE(manager.With(*light.lease, [&](ObjectHandle) noexcept {
        const Package* package =
            asset_test::Pointer<Package>(manager.Registry(), light.lease->Package());
        if (package == nullptr) {
            return;
        }

        auto bytes = package->BulkBytes(light.entry->depthMap.depthSamples);
        same = bytes && bytes.Value().Size() == LitDepthBytes &&
               memcmp(bytes.Value().Data(), scene.depth.Data(), LitDepthBytes) == 0;
    }));
    CHECK(same);
    CHECK(manager.OpenStreamedBulk(*light.lease, light.entry->depthMap.depthSamples).Error() ==
          ErrorCode::Unsupported);
    // 등록부 밖에서 더 쥐려면 lease를 복제한다.
    auto copy = manager.DuplicateLease(*light.lease);
    CHECK(copy && copy.Value().IsValid());
}

// 컴포넌트 굽기 키는 MakeEntityRef 값의 키이고, 단독 편입은 author와 같고 Level 인스턴스 편입은
// 다르다. Actor 아래 객체가 아니면(Level) InvalidArgument다.
TEST(StaticLightingWorld_ComponentLightBakeKeyFollowsEntityRef) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LightBakeKey authoredKey = scene.AuthoredKey(authored);
    REQUIRE(!authoredKey.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    const ObjectHandle standalone = scene.Adopt(authored, 0);
    const ObjectHandle instanced = scene.Adopt(authored, 0, LitInstanceGuid);
    REQUIRE(!standalone.IsNull() && !instanced.IsNull());
    const ObjectHandle component = scene.ComponentOf(standalone);
    const ObjectHandle instanceComponent = scene.ComponentOf(instanced);
    REQUIRE(!component.IsNull() && !instanceComponent.IsNull());
    auto key = MakeLightBakeKey(world, env.allocator, component);
    REQUIRE(key);
    auto ref = world.MakeEntityRef(env.allocator, component);
    REQUIRE(ref);
    CHECK(key.Value() == MakeLightBakeKey(ref.Value().entity, ref.Value().subPath.View()));
    CHECK(key.Value() == authoredKey);
    auto instanceKey = MakeLightBakeKey(world, env.allocator, instanceComponent);
    REQUIRE(instanceKey);
    CHECK(!(instanceKey.Value() == key.Value()));
    CHECK(MakeLightBakeKey(world, env.allocator, standalone).Error() == ErrorCode::InvalidArgument);
}

} // namespace level_lighting_registry_tests_file
