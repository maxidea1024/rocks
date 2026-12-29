#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include "LevelLightingRegistryFixture.h"

// 등록부가 다시 구운 자료를 새 판으로 바꾸는 시험이다(Docs/Design/Ignis 14.16.3절 "새 판으로
// 옮기기"). 장면은 LevelLightingRegistryFixture.h에 있고, 새 판을 기다리는 동안의 유효성 판정은
// LightingValidityTests.cpp가 본다.
using namespace rocks;
namespace level_lighting_registry_reload_tests_file {

using namespace rocks::lighting_registry_test;

namespace {

// id를 round번 다시 구운 자료다. 인스턴스 키의 low는 keyLow다.
LitSpec RebakedSpec(uint64 id, uint64 keyLow, uint64 round, bool instanceVolume = false) noexcept {
    LitSpec spec = SpecOf(id, keyLow, instanceVolume);
    spec.round = round;
    return spec;
}

uint32 LiveLeases(RegistryScene& scene) noexcept {
    AssetManagerSnapshot snapshot(scene.env.allocator);
    CHECK(scene.rig.manager->Describe(snapshot).IsOk());
    return snapshot.liveLeases;
}

} // namespace

// 다른 곳이 옛 판을 쥐고 있어도 새 자료가 올라온다. 새 판이 준비될 때까지 옛 등록은 그대로이고,
// 바뀔 때 Unregistering과 Registered가 인스턴스 Level에도 한 번씩 온다.
TEST(StaticLightingWorld_RegistryReloadsRebakedData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel body = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1, true);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    World& world = *scene.world;
    const ObjectHandle level = scene.Adopt(mainSource, LitAId, {}, true);
    const ObjectHandle instance = scene.Adopt(body, 0, LitInstanceGuid);
    REQUIRE((!level.IsNull() && !instance.IsNull()));
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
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

    // 같은 id를 다시 정하는 것만으로는 다시 읽지 않는다.
    const uint64 firstSerial = registry.FindInstance(LitKey(1), 0).serial;
    REQUIRE(world.SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(scene.SettleChanges());
    CHECK((changes.count == 0u && registry.FindInstance(LitKey(1), 0).serial == firstSerial));

    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    LitVersion next;
    REQUIRE(next.Write(RebakedSpec(LitAId, 2, 1, true)));
    REQUIRE(scene.Save(next.scene, {LitAId}));
    CHECK((changes.count == 0u && registry.FindInstance(LitKey(1), 0).IsFound()));
    registry.RequestChangedData();
    CHECK((registry.IsRegistered(level) && !registry.IsPending(level)));
    CHECK((registry.Stats().registered == 1u && registry.Stats().pending == 0u));
    CHECK((changes.count == 0u && registry.FindInstance(LitKey(1), 0).serial == firstSerial));

    REQUIRE(scene.rig.Settle());
    REQUIRE(changes.count == 4u);
    CHECK(changes.Has(0, level, LevelLightingChange::Unregistering));
    CHECK(changes.Has(1, instance, LevelLightingChange::Unregistering));
    CHECK(changes.Has(2, level, LevelLightingChange::Registered));
    CHECK(changes.Has(3, instance, LevelLightingChange::Registered));
    CHECK(!registry.FindInstance(LitKey(1), 0).IsFound());
    const LightmapInstanceFound found = registry.FindInstance(LitKey(2), 0);
    REQUIRE((found.IsFound() && found.atlas != nullptr));
    CHECK((found.level == level && found.serial > firstSerial));
    CHECK(found.atlas->hqCoefficients == FixedId(LitNextTextureIds[0]));
    CHECK(registry.ChangeRevision() > revision);
    CHECK((registry.Stats().registered == 1u && registry.Stats().pending == 0u));

    // 바꾼 뒤에는 더 요청하지 않는다. 옛 판은 다른 곳의 lease만 남는다.
    REQUIRE(scene.SettleChanges());
    CHECK((changes.count == 4u && LiveLeases(scene) == 2u));
    other = AssetLease();
    REQUIRE(scene.SettleChanges());
    CHECK((changes.count == 4u && LiveLeases(scene) == 1u));
    // 관계없는 준비가 도는 동안의 게시는 같은 새 판을 한 번 더 바꾼다. 조명은 다시 올리지 않는다.
    REQUIRE((scene.Refresh({LitAId}) && scene.SettleChanges()));
    CHECK((changes.count == 4u && LiveLeases(scene) == 1u));
    CHECK((registry.Stats().failed == 0u && logs.Unloadable() == 0u));

    // 새 판을 읽는 중에 Level이 내려간다.
    LitVersion last;
    REQUIRE(last.Write(RebakedSpec(LitAId, 3, 2, true), true));
    REQUIRE(scene.Save(last.scene, {LitAId}));
    registry.RequestChangedData();
    const uint64 stale = registry.Stats().staleNotices;
    REQUIRE(world.DestroyLevel(level));
    REQUIRE(scene.SettleChanges());
    CHECK((registry.Stats().staleNotices == stale + 1 && registry.Stats().registered == 0u));
    CHECK((!registry.FindInstance(LitKey(3), 0).IsFound() && LiveLeases(scene) == 0u));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 텍스처만 다시 저장하면 자료의 lease만 새 판으로 바뀐다. 등록 번호·알림·ChangeRevision은 그대로다.
TEST(StaticLightingWorld_RegistryKeepsRegistrationForTextures) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(true);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    CHECK(registry.ChangeRevision() == 0u);
    const ObjectHandle level = scene.Adopt(source, LitAId, {}, true);
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    const uint64 serial = registry.FindInstance(LitKey(1), 0).serial;
    const uint64 revision = registry.ChangeRevision();
    CHECK((serial != 0u && revision != 0u));
    CHECK(registry.FindLight(LitKey(0x101)).serial == serial);
    usize visited = 0;
    registry.ForEachRegistered([&](ObjectHandle found, uint64 registration,
                                   Span<const LightingAtlasTextures> atlases,
                                   bool isCell) noexcept {
        ++visited;
        CHECK((found == level && registration == serial && !isCell));
        CHECK((atlases.Size() == 1u && atlases[0].staticShadow == FixedId(LitTextureIds[3])));
    });
    CHECK(visited == 1u);

    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    const usize units = scene.rig.UnitCount();
    const uint32 version = scene.rig.manager->AssetRevision(FixedId(LitAId));
    REQUIRE(scene.Refresh({LitTextureIds[3]}));
    CHECK(scene.rig.manager->AssetRevision(FixedId(LitAId)) > version);
    REQUIRE(scene.SettleChanges());
    CHECK((changes.count == 0u && registry.IsRegistered(level)));
    CHECK(registry.FindInstance(LitKey(1), 0).serial == serial);
    CHECK(registry.ChangeRevision() == revision);
    // 등록부가 옛 판을 놓았다.
    CHECK((scene.rig.UnitCount() == units && LiveLeases(scene) == 1u));
    // lease는 새 판의 것이다.
    AssetLease resident;
    REQUIRE(scene.MakeResident(LitAId, resident));
    const LightmapInstanceFound found = registry.FindInstance(LitKey(1), 0);
    REQUIRE((found.IsFound() && found.lease != nullptr));
    ObjectHandle held;
    ObjectHandle current;
    REQUIRE(scene.rig.manager->With(*found.lease,
                                    [&](ObjectHandle object) noexcept { held = object; }));
    REQUIRE(
        scene.rig.manager->With(resident, [&](ObjectHandle object) noexcept { current = object; }));
    CHECK((!held.IsNull() && held == current));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// publishId가 없는 자료(그 칸이 생기기 전에 구운 것)는 같은 게시인지 알 수 없으므로 늘 다시 올린다.
TEST(StaticLightingWorld_RegistryReloadsDataWithoutPublishId) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(true);
    LitSpec spec = SpecOf(LitAId, 1);
    spec.hasPublishId = false;
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(source, LitAId, {}, true);
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    const uint64 serial = registry.FindInstance(LitKey(1), 0).serial;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    REQUIRE((scene.Refresh({LitAId}) && scene.SettleChanges()));
    REQUIRE(changes.count == 2u);
    CHECK(changes.Has(0, level, LevelLightingChange::Unregistering));
    CHECK(changes.Has(1, level, LevelLightingChange::Registered));
    CHECK(registry.FindInstance(LitKey(1), 0).serial > serial);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 새 판을 읽는 중에 또 바뀌면 마지막 것이 남는다. 바뀌는 때가 준비 전이든 로드 중이든 같다. 그동안
// 구운 조명이 비는 프레임은 없다.
TEST(StaticLightingWorld_RegistryKeepsLastOfTwoChanges) {
    for (const bool isLoading : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        RegistryScene scene(env);
        scene.isRefreshable = true;
        REQUIRE(scene.MakeAuthor());
        const AuthoredLevel source = scene.Author(false);
        const LitSpec spec = SpecOf(LitAId, 1);
        REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
        LevelLightingRegistry& registry = *scene.registry;
        const ObjectHandle level = scene.Adopt(source, LitAId);
        REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
        LitVersion second;
        LitVersion third;
        REQUIRE(second.Write(RebakedSpec(LitAId, 2, 1)));
        REQUIRE(third.Write(RebakedSpec(LitAId, 3, 2), true));
        REQUIRE(scene.Save(second.scene, {LitAId}));
        registry.RequestChangedData();
        // 준비를 넘겨받아 파일을 읽기 시작한다(IO는 아직 끝나지 않았다).
        REQUIRE((!isLoading || scene.rig.Pump()));
        REQUIRE(scene.Save(third.scene, {LitAId}));
        constexpr uint32 Frames = 6;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            registry.RequestChangedData();
            CHECK((registry.IsRegistered(level) && registry.Stats().pending == 0u));
            REQUIRE(scene.rig.Settle());
        }

        CHECK((registry.FindInstance(LitKey(3), 0).IsFound() &&
               !registry.FindInstance(LitKey(2), 0).IsFound() &&
               !registry.FindInstance(LitKey(1), 0).IsFound()));
        CHECK((registry.Stats().registered == 1u && registry.Stats().failed == 0u));
        CHECK((scene.rig.manager->PendingRefreshes() == 0u && LiveLeases(scene) == 1u));
    }
}

// 에셋 바꾸기와 자료 id 알림의 순서가 결과를 바꾸지 않는다. id가 달라지면 새 자료를 처음부터 읽고
// 읽던 새 판은 버린다.
TEST(StaticLightingWorld_RegistryFollowsDataChange) {
    for (const bool isNoticeFirst : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        RegistryScene scene(env);
        scene.isRefreshable = true;
        REQUIRE(scene.MakeAuthor());
        const AuthoredLevel source = scene.Author(false);
        const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
        REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
        LevelLightingRegistry& registry = *scene.registry;
        World& world = *scene.world;
        const ObjectHandle level = scene.Adopt(source, LitAId);
        REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
        LitVersion next;
        REQUIRE(next.Write(RebakedSpec(LitAId, 3, 1)));
        REQUIRE((!isNoticeFirst || world.SetLevelLightingData(level, FixedId(LitAId))));
        REQUIRE(scene.Save(next.scene, {LitAId}));
        REQUIRE((isNoticeFirst || world.SetLevelLightingData(level, FixedId(LitAId))));
        CHECK((registry.IsRegistered(level) && registry.FindInstance(LitKey(1), 0).IsFound()));
        REQUIRE(scene.SettleChanges());
        CHECK((registry.FindInstance(LitKey(3), 0).IsFound() &&
               !registry.FindInstance(LitKey(1), 0).IsFound()));

        // 읽던 새 판을 버린다.
        REQUIRE(scene.Refresh({LitAId}));
        registry.RequestChangedData();
        const uint64 stale = registry.Stats().staleNotices;
        REQUIRE(world.SetLevelLightingData(level, FixedId(LitBId)));
        CHECK((registry.IsPending(level) && registry.Stats().registered == 0u));
        CHECK(!registry.FindInstance(LitKey(3), 0).IsFound());
        REQUIRE(scene.SettleChanges());
        CHECK((registry.IsRegistered(level) && registry.FindInstance(LitKey(2), 0).IsFound()));
        CHECK((registry.Stats().staleNotices == stale + 1 && registry.Stats().pending == 0u));
        CHECK(LiveLeases(scene) == 1u);
    }
}

// 새 판을 읽지 못하면 옛 등록을 둔다. 실패한 자료는 어느 에셋이든 바뀔 때마다 다시 요청하지만, 그
// 때문에 상태와 pending이 흔들리거나 Warning이 되풀이되지 않는다. 고친 파일은 올라온다.
TEST(StaticLightingWorld_RegistryKeepsOldDataWhenNextFails) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(source, LitAId);
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    LitVersion broken;
    LitSpec brokenSpec = RebakedSpec(LitAId, 3, 1);
    brokenSpec.corrupt = true;
    REQUIRE(broken.Write(brokenSpec));
    REQUIRE((scene.Save(broken.scene, {LitAId}) && scene.SettleChanges()));
    CHECK((registry.IsRegistered(level) && registry.FindInstance(LitKey(1), 0).IsFound()));
    CHECK((changes.count == 0u && registry.Stats().failed == 1u && logs.Unloadable() == 1u));

    constexpr uint32 Edits = 3;
    for (uint32 edit = 0; edit < Edits; ++edit) {
        REQUIRE(scene.Refresh({LitBId}));
        registry.RequestChangedData();
        CHECK((registry.IsRegistered(level) && registry.Stats().pending == 0u));
        REQUIRE(scene.rig.Settle());
        CHECK((registry.IsRegistered(level) && registry.Stats().pending == 0u));
    }

    CHECK((changes.count == 0u && registry.Stats().failed == 1u && logs.Unloadable() == 1u));
    LitVersion repaired;
    REQUIRE(repaired.Write(RebakedSpec(LitAId, 4, 2), true));
    REQUIRE((scene.Save(repaired.scene, {LitAId}) && scene.SettleChanges()));
    CHECK(registry.FindInstance(LitKey(4), 0).IsFound());
    CHECK((changes.count == 2u && registry.Stats().failed == 1u && LiveLeases(scene) == 1u));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 처음부터 읽지 못한 자료는 파일이 생기면 살아난다. 다른 에셋이 바뀌거나, 같은 id를 다시 정하면
// 다시 요청한다. 그 전까지 미구움이고 Warning은 한 번이다.
TEST(StaticLightingWorld_RegistryRecoversMissingData) {
    for (const bool isNotice : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        RegistryLogs logs;
        REQUIRE(logs.started);
        RegistryScene scene(env);
        scene.isRefreshable = true;
        REQUIRE(scene.MakeAuthor());
        const AuthoredLevel source = scene.Author(false);
        const LitSpec spec = SpecOf(LitAId, 1);
        REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
        LevelLightingRegistry& registry = *scene.registry;
        const ObjectHandle level = scene.Adopt(source, LitCId);
        REQUIRE(!level.IsNull());
        REQUIRE(scene.rig.Settle());
        CHECK((!registry.IsRegistered(level) && !registry.IsPending(level)));
        CHECK((registry.Stats().failed == 1u && logs.Unloadable() == 1u));
        REQUIRE((scene.Refresh({LitAId}) && scene.SettleChanges()));
        REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitCId)));
        REQUIRE(scene.rig.Settle());
        CHECK((!registry.IsRegistered(level) && !registry.IsPending(level)));
        CHECK((registry.Stats().failed == 1u && logs.Unloadable() == 1u));

        LitVersion made;
        REQUIRE(made.Write(SpecOf(LitCId, 3), true));
        REQUIRE(scene.SaveFiles(made.scene));
        ChangeRecord changes;
        REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
        REQUIRE((isNotice ? scene.world->SetLevelLightingData(level, FixedId(LitCId)).IsOk()
                          : scene.Refresh({LitAId})));
        REQUIRE(scene.SettleChanges());
        REQUIRE((registry.IsRegistered(level) && changes.count == 1u));
        CHECK(changes.Has(0, level, LevelLightingChange::Registered));
        CHECK((registry.FindInstance(LitKey(3), 0).IsFound() && registry.Stats().pending == 0u));
        REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
    }
}

// 로더가 아직 모르는 자료(에디터에서 아무도 요청하지 않은 에셋)도 읽는다. 처음 구운 Level과 이미
// 구운 Level을 여는 것이 이 경우다. 정말 없는 자료는 요청이 실패한다.
TEST(StaticLightingWorld_RegistryRequestsUnknownData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel opened = scene.Author(false);
    const AuthoredLevel baked = scene.Author(false);
    const AuthoredLevel missing = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    LitVersion added;
    const LitSpec specs[] = {SpecOf(LitBId, 2), SpecOf(LitCId, 3)};
    REQUIRE((added.Write(Span<const LitSpec>(specs)) && scene.SaveFiles(added.scene)));
    auto unknown = scene.rig.manager->AcquireResidentLease(FixedId(LitBId));
    REQUIRE((!unknown && unknown.Error() == ErrorCode::NotFound));

    const ObjectHandle openedLevel = scene.Adopt(opened, LitBId);
    const ObjectHandle bakedLevel = scene.Adopt(baked, 0);
    REQUIRE((!openedLevel.IsNull() && !bakedLevel.IsNull()));
    CHECK(registry.IsPending(openedLevel));
    REQUIRE(scene.world->SetLevelLightingData(bakedLevel, FixedId(LitCId)));
    CHECK((registry.IsPending(bakedLevel) && registry.Stats().pending == 2u));
    REQUIRE(scene.rig.Settle());
    CHECK((registry.IsRegistered(openedLevel) && registry.IsRegistered(bakedLevel)));
    CHECK((registry.FindInstance(LitKey(2), 0).IsFound() &&
           registry.FindInstance(LitKey(3), 0).IsFound()));
    CHECK((registry.Stats().failed == 0u && registry.Stats().pending == 0u));
    CHECK(logs.Unloadable() == 0u);

    const ObjectHandle missingLevel = scene.Adopt(missing, LitMissingId);
    REQUIRE((!missingLevel.IsNull() && scene.rig.Settle()));
    CHECK((!registry.IsRegistered(missingLevel) && !registry.IsPending(missingLevel)));
    CHECK((registry.Stats().failed == 1u && registry.Stats().pending == 0u));
    CHECK(logs.Unloadable() == 1u);
}

// 관계없는 에셋의 쿠킹이 오래 걸려 바꾸기가 하나도 끝나지 않아도 새 판을 바로 읽는다. 그 쿠킹이
// 끝나 같은 새 판으로 한 번 더 바뀌어도 알리지 않는다.
TEST(StaticLightingWorld_RegistryReloadsWhileOthersPrepare) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(source, LitAId);
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    LitVersion unrelated;
    REQUIRE((unrelated.Write(SpecOf(LitCId, 9)) && scene.SaveFiles(unrelated.scene)));
    scene.preparer.held = FixedId(LitCId);
    AssetRequest request;
    request.id = FixedId(LitCId);
    auto cooking = scene.rig.manager->RequestAsset(request);
    REQUIRE(static_cast<bool>(cooking));
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    // 앞 판의 텍스처를 두고 자료만 다시 굽는다(unrelated가 새 텍스처 id를 썼다).
    LitVersion next;
    REQUIRE((next.Write(RebakedSpec(LitAId, 2, 1), true) && scene.Save(next.scene, {LitAId})));
    REQUIRE(scene.rig.manager->CompletedRefreshes() == 0u);
    registry.RequestChangedData();
    REQUIRE(scene.rig.Settle());
    CHECK((registry.FindInstance(LitKey(2), 0).IsFound() &&
           !registry.FindInstance(LitKey(1), 0).IsFound()));
    CHECK((changes.count == 2u && scene.rig.manager->PendingRefreshes() == 1u));

    scene.preparer.held = AssetId{};
    REQUIRE(scene.SettleChanges());
    CHECK((registry.IsRegistered(level) && registry.FindInstance(LitKey(2), 0).IsFound()));
    CHECK((changes.count == 2u && registry.Stats().failed == 0u));
    CHECK(scene.rig.manager->CompletedRefreshes() == 1u);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 바뀐 자료를 새로 쓰는 Level은 다른 곳이 옛 판을 쥐고 있어도 새 판을 읽는다.
TEST(StaticLightingWorld_RegistryStartsFromNewVersion) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(first, LitAId);
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    LitVersion next;
    REQUIRE((next.Write(RebakedSpec(LitAId, 2, 1)) && scene.Save(next.scene, {LitAId})));
    REQUIRE(scene.world->DestroyLevel(level));
    const ObjectHandle again = scene.Adopt(second, LitAId);
    REQUIRE(!again.IsNull());
    CHECK((registry.IsPending(again) && registry.Stats().pending == 1u));
    REQUIRE(scene.SettleChanges());
    CHECK((registry.IsRegistered(again) && registry.Stats().pending == 0u));
    CHECK((registry.FindInstance(LitKey(2), 0).IsFound() &&
           !registry.FindInstance(LitKey(1), 0).IsFound()));
}

// 처음 읽기가 끝나기 전에 다시 구워도 새 자료 하나만 올라온다. 묶이기 전에 다시 구웠으면 묶일 때
// 새 판을 읽는다.
TEST(StaticLightingWorld_RegistryReloadsBeforeReady) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(false)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    // 묶이지 않은 등록부는 할 일이 없다.
    registry.RequestChangedData();
    CHECK((registry.IsPending(level) && registry.Stats().pending == 1u));
    AssetLease other;
    REQUIRE(scene.MakeResident(LitAId, other));
    LitVersion second;
    REQUIRE((second.Write(RebakedSpec(LitAId, 2, 1)) && scene.Save(second.scene, {LitAId})));
    REQUIRE(registry.BindManager(*scene.rig.manager));
    CHECK(registry.IsPending(level));
    REQUIRE((scene.SettleChanges() && registry.IsRegistered(level)));
    CHECK(registry.FindInstance(LitKey(2), 0).IsFound());

    // 요청 중이다.
    REQUIRE((scene.world->SetLevelLightingData(level, AssetId{}) && scene.SettleChanges()));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE(registry.IsPending(level));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    CHECK((registry.IsPending(level) && registry.Stats().pending == 1u));
    LitVersion third;
    REQUIRE((third.Write(RebakedSpec(LitAId, 3, 2), true) && scene.Save(third.scene, {LitAId})));
    REQUIRE(scene.SettleChanges());
    CHECK((registry.IsRegistered(level) && registry.Stats().registered == 1u));
    CHECK((registry.FindInstance(LitKey(3), 0).IsFound() &&
           !registry.FindInstance(LitKey(2), 0).IsFound()));
    CHECK((registry.Stats().pending == 0u && registry.Stats().failed == 0u));
}

// 자료를 비우면 구운 조명이 없어지고, 처음 구운 Level에는 새로 생긴다. 새 판을 읽는 중 World가
// 닫혀도 늦은 callback은 등록부에 닿지 않는다.
TEST(StaticLightingWorld_RegistryAddsAndRemovesData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(authored, 0);
    REQUIRE(!level.IsNull());
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    CHECK(registry.IsPending(level));
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(level)));
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    CHECK((!registry.IsRegistered(level) && !registry.IsPending(level)));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE((scene.SettleChanges() && registry.IsRegistered(level)));

    LitVersion next;
    REQUIRE((next.Write(RebakedSpec(LitAId, 2, 1)) && scene.Save(next.scene, {LitAId})));
    registry.RequestChangedData();
    REQUIRE(scene.world->Shutdown());
    scene.world.Reset();
    scene.registry = nullptr;
    REQUIRE((scene.rig.Settle() && scene.rig.Settle()));
    CHECK(LiveLeases(scene) == 0u);
}

// 두 World가 같은 자료를 쓰면 저마다 바꾼다. 한쪽이 먼저 읽어 둔 새 판은 다른 쪽이 바로 올린다.
TEST(StaticLightingWorld_RegistryReloadsInEachWorld) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel source = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(source, LitAId).IsNull());
    UniquePtr<World> world = scene.NewWorld(2);
    REQUIRE(world.Get() != nullptr);
    LevelLightingRegistry* other = world->GetSubsystem<LevelLightingRegistry>();
    REQUIRE((other != nullptr && other->BindManager(*scene.rig.manager)));
    LevelAdoptOptions options;
    options.lightingData = FixedId(LitAId);
    REQUIRE(!scene.AdoptInto(*world, source, Move(options)).IsNull());
    REQUIRE(scene.rig.Settle());
    REQUIRE((registry.FindInstance(LitKey(1), 0).IsFound() &&
             other->FindInstance(LitKey(1), 0).IsFound()));

    LitVersion next;
    REQUIRE((next.Write(RebakedSpec(LitAId, 2, 1)) && scene.Save(next.scene, {LitAId})));
    REQUIRE(scene.SettleChanges());
    CHECK(registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK((other->FindInstance(LitKey(1), 0).IsFound() &&
           !other->FindInstance(LitKey(2), 0).IsFound()));
    other->RequestChangedData();
    CHECK((other->FindInstance(LitKey(2), 0).IsFound() &&
           !other->FindInstance(LitKey(1), 0).IsFound()));
    REQUIRE(scene.rig.Settle());
    CHECK(LiveLeases(scene) == 2u);
    REQUIRE(world->Shutdown());
}

// 쿠킹한 몫(주 Level과 셀)은 에셋이 바뀌어도 그대로다. 주 Level의 자료를 쓰는 셀에는 새 판이 오를
// 때 알린다.
TEST(StaticLightingWorld_RegistryReloadWithCells) {
    constexpr AssetId MapAsset{Guid{0x4d4150, 1}};
    constexpr AssetId CellTexture{Guid{0x7e, 2}};
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel cellSource = scene.Author(false);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const LightBakeKey cellKeys[] = {scene.AuthoredKey(cellSource)};
    auto cellPart = scene.MakePart(cellKeys, CellTexture, false);
    REQUIRE(static_cast<bool>(cellPart));
    const ObjectHandle mainLevel = scene.Adopt(mainSource, LitAId, {}, true, MapAsset);
    const ObjectHandle cell = scene.Adopt(cellSource, 0, {}, false, MapAsset, 0, Move(cellPart));
    REQUIRE((!mainLevel.IsNull() && !cell.IsNull()));
    REQUIRE((scene.rig.Settle() && registry.IsRegistered(mainLevel)));
    const uint64 cellSerial = registry.FindInstance(cellKeys[0], 0).serial;
    const uint64 cellRevision = registry.CellRevision();
    REQUIRE(cellSerial != 0u);
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    LitVersion next;
    REQUIRE((next.Write(RebakedSpec(LitAId, 2, 1)) && scene.Save(next.scene, {LitAId})));
    REQUIRE(scene.SettleChanges());
    REQUIRE(changes.count == 4u);
    CHECK(changes.Has(0, mainLevel, LevelLightingChange::Unregistering));
    CHECK(changes.Has(1, cell, LevelLightingChange::Unregistering));
    CHECK(changes.Has(2, mainLevel, LevelLightingChange::Registered));
    CHECK(changes.Has(3, cell, LevelLightingChange::Registered));
    CHECK(registry.FindInstance(LitKey(2), 0).level == mainLevel);
    CHECK(registry.FindInstance(cellKeys[0], 0).serial == cellSerial);
    CHECK((registry.CellRevision() == cellRevision && registry.Stats().registered == 2u));
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

} // namespace level_lighting_registry_reload_tests_file
