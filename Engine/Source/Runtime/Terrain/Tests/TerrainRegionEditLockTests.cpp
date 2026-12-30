// 지형 region 편집 잠금 시험이다(Docs/Design/Terrain 2.2절 TN2b2b2·12장): 상속 필드와 마커 없는
// 덮어쓰기 가능 필드는 User·Tool 편집(EditField·InteractiveEdit·CanEditTargets)을 거부하고
// Propagation·undo는 받는다, 마커를 붙이면 허용(대소문자만 다른 마커 포함)·떼면 다시 거부, 공유
// 속성 밖 필드 허용, 주인 Terrain은 잠기지 않음, World 밖 region(원형)은 상속 필드만 열림, 이름
// pool 없는 World는 마커가 있으면 Error, 테이블 항목마다 필드 id 조회 왕복(모든 빌드).
#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_region_edit_lock_tests_file {

namespace {

// region 형의 최상위 필드 경로다.
bool LockParse(TerrainTestWorld& fixture, const char* name, PropertyPathBuffer& path) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<TerrainRegion>());
    return lease && ParsePropertyPath(lease.Value(), StringView(name), path).IsOk();
}

} // namespace

// 표 항목마다 region 형의 필드 id가 그 항목으로 돌아온다(빌드마다 있는 항목만 — 에디터 전용
// 항목은 에디터 데이터 빌드에만). 공유 속성이 아닌 필드와 빈 id는 없다.
TEST(Terrain_SharedPropertyByField) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    for (const TerrainSharedProperty& property : TerrainSharedProperties()) {
        PropertyPathBuffer path;
        auto lease = fixture.types.Acquire(ObjectTypeIdOf<TerrainRegion>());
        REQUIRE(lease);
        REQUIRE(ParsePropertyPath(lease.Value(), property.name, path));
        CHECK(FindTerrainSharedPropertyByField(path.View().steps[0].fieldId) == &property);
    }

    const char* const outside[] = {"terrain", "overriddenSharedProperties", "sectionBase"};
    for (const char* name : outside) {
        PropertyPathBuffer path;
        REQUIRE(LockParse(fixture, name, path));
        CHECK(FindTerrainSharedPropertyByField(path.View().steps[0].fieldId) == nullptr);
    }

    CHECK(FindTerrainSharedPropertyByField(Guid{}) == nullptr);
    REQUIRE(fixture.world->Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr int64 LockEditedMaxLod = 4;
// TerrainProxy::maxLodLevel 기본값이다(UE MaxLODLevel −1).
constexpr int32 LockDefaultMaxLod = -1;
// 잠금이 보는 출처(User·Tool)와 보지 않는 출처다.
constexpr EditOrigin LockSourcedOrigins[] = {EditOrigin::User, EditOrigin::Tool};
constexpr EditOrigin LockPassingOrigins[] = {EditOrigin::Propagation, EditOrigin::Undo};

FieldValue LockInt(Allocator& allocator, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

FieldValue LockBool(Allocator& allocator, bool value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Bool;
    field.boolean = value;
    return field;
}

// 출처마다 CanEditTargets 답이 expected인지다.
bool LockAnswers(World& world, Span<const ObjectHandle> targets, const PropertyPathBuffer& path,
                 Span<const EditOrigin> origins, uint32 expected) noexcept {
    for (const EditOrigin origin : origins) {
        auto answer = CanEditTargets(world.Objects(), world.Access(), targets, path.View(), origin);
        if (!answer || answer.Value() != expected) {
            return false;
        }
    }

    return true;
}

} // namespace

// 상속 필드(maxLodLevel)는 User·Tool 편집(EditField·InteractiveEdit)이 Unsupported이고 아무것도
// 쓰지 않는다. Propagation·Undo 질문은 받고 Propagation 편집은 쓰인다. 주인 Terrain의 같은 필드는
// User 편집이 쓰이고, 복사는 잠금과 관계없이 주인 값을 쓴다.
TEST(Terrain_RegionEditLockInherited) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);

    PropertyPathBuffer path;
    REQUIRE(LockParse(fixture, "maxLodLevel", path));
    const FieldValue edited = LockInt(fixture.allocator, LockEditedMaxLod);
    const ObjectHandle targets[] = {region.Value()};
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(EditField(world.Objects(), world.Access(), targets, path.View(), edited,
                        EditChangeKind::Committed, origin)
                  .Error() == ErrorCode::Unsupported);
        const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
        CHECK(InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, origin})
                  .Error() == ErrorCode::Unsupported);
    }

    // 기본 출처는 User다.
    auto refused = CanEditTargets(world.Objects(), world.Access(), targets, path.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 0);
    CHECK(LockAnswers(world, targets, path, LockSourcedOrigins, 0));
    CHECK(LockAnswers(world, targets, path, LockPassingOrigins, NoTargetIndex));
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.maxLodLevel == LockDefaultMaxLod);
    }));

    // 주인 → region 복사는 받는다.
    auto propagated = EditField(world.Objects(), world.Access(), targets, path.View(), edited,
                                EditChangeKind::Committed, EditOrigin::Propagation);
    REQUIRE(propagated);
    CHECK(propagated.Value().written == 1);

    // 주인은 잠그지 않는다(UE GetLandscapeActor() == this).
    const ObjectHandle owners[] = {terrain.Value()};
    CHECK(LockAnswers(world, owners, path, LockSourcedOrigins, NoTargetIndex));
    auto owned = EditField(world.Objects(), world.Access(), owners, path.View(),
                           LockInt(fixture.allocator, LockEditedMaxLod + 1),
                           EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(owned);
    CHECK(owned.Value().written == 1);

    // 상속 필드 복사는 잠금과 관계없이 주인 값을 쓴다.
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), targets);
    REQUIRE(copied);
    CHECK(copied.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.maxLodLevel == LockEditedMaxLod + 1);
    }));
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 덮어쓰기 가능 필드(holdout)는 마커가 없으면 User·Tool 편집이 거부되고, 토글로 붙이면 받으며
// (대소문자만 다른 마커도 같다), 떼면 주인 값으로 돌아가 다시 거부된다. 공유 속성 밖 필드
// (terrain)는 늘 받는다. 여러 region 중 하나만 표시했으면 CanEditTargets가 표시하지 않은 region의
// 색인을 낸다.
TEST(Terrain_RegionEditLockOverridable) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name upperHoldout = fixture.Intern("HOLDOUT");
    REQUIRE(upperHoldout != Name{});
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    auto other = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region && other);

    PropertyPathBuffer holdout;
    PropertyPathBuffer owner;
    REQUIRE(LockParse(fixture, "holdout", holdout));
    REQUIRE(LockParse(fixture, "terrain", owner));
    const FieldValue on = LockBool(fixture.allocator, true);
    const ObjectHandle targets[] = {region.Value()};
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(EditField(world.Objects(), world.Access(), targets, holdout.View(), on,
                        EditChangeKind::Committed, origin)
                  .Error() == ErrorCode::Unsupported);
        const EditItem items[] = {{holdout.View(), EditChangeKind::Interactive}};
        CHECK(InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, origin})
                  .Error() == ErrorCode::Unsupported);
    }

    CHECK(LockAnswers(world, targets, holdout, LockPassingOrigins, NoTargetIndex));
    CHECK(LockAnswers(world, targets, owner, LockSourcedOrigins, NoTargetIndex));

    // 붙이면 받는다.
    REQUIRE(SetTerrainSharedPropertyOverride(world, terrain.Value(), targets, "holdout", true,
                                             EditOrigin::User));
    CHECK(LockAnswers(world, targets, holdout, LockSourcedOrigins, NoTargetIndex));
    auto edited = EditField(world.Objects(), world.Access(), targets, holdout.View(), on,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.IsOverridden("holdout") && value.IsOverridden("HOLDOUT"));
        CHECK(!value.IsOverridden("castShadow"));
    }));

    // 둘 중 표시하지 않은 region의 색인이 거부다.
    const ObjectHandle both[] = {region.Value(), other.Value()};
    CHECK(LockAnswers(world, both, holdout, LockSourcedOrigins, 1));

    // 떼면 주인 값으로 돌아가고 다시 잠긴다.
    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), targets, "holdout",
                                                     false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(!value.holdout);
        CHECK(value.overriddenSharedProperties.IsEmpty());
    }));
    CHECK(LockAnswers(world, targets, holdout, LockSourcedOrigins, 0));

    // 대소문자만 다른 불러온 마커도 같은 이름이다.
    REQUIRE(world.With<TerrainRegion>(other.Value(), [&](TerrainRegion& value) noexcept {
        return value.overriddenSharedProperties.TryPushBack(upperHoldout);
    }));
    const ObjectHandle others[] = {other.Value()};
    CHECK(LockAnswers(world, others, holdout, LockSourcedOrigins, NoTargetIndex));
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// Outliner는 region을 등록된 지형의 주인 아래에 보인다. 주인이 없으면 부모가 없다.
TEST(Terrain_RegionOutlinerParent) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Guid guid{0x6f75746c696e6572ull, 1};
    const auto spawn = [&](auto deferred) noexcept {
        CHECK(deferred);
        const ObjectHandle actor = deferred ? deferred.Value() : ObjectHandle{};
        CHECK(world.With<TerrainProxy>(
            actor, [&](TerrainProxy& value) noexcept { value.terrainGuid = guid; }));
        CHECK(world.FinishSpawning(actor));
        return actor;
    };
    const auto parentOf = [&](ObjectHandle actor) noexcept {
        auto parent = world.With<Actor>(
            actor, [](const Actor& value) noexcept { return value.OutlinerParent(); });
        CHECK(parent);
        return parent ? parent.Value() : actor;
    };
    const ObjectHandle region = spawn(world.SpawnActorDeferred<TerrainRegion>());
    CHECK(parentOf(region).IsNull());
    const ObjectHandle owner = spawn(world.SpawnActorDeferred<Terrain>());
    CHECK(parentOf(region) == owner && parentOf(owner).IsNull());
    REQUIRE(world.DestroyActor(owner) && world.Settle());
    CHECK(parentOf(region).IsNull());
    TerrainRegion outside(fixture.allocator);
    CHECK(outside.OutlinerParent().IsNull());
    REQUIRE(world.Shutdown());
}

// World 밖 region(원형 — UE IsTemplate)은 상속 필드를 열고, 덮어쓰기 가능 필드는 마커가 없으면
// 잠근다(UE streaming proxy). 마커가 있으면 이름을 대조할 pool이 없어 연다(2.2절 한계). hook을
// 직접 묻는다.
TEST(Terrain_RegionEditLockOutsideWorld) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    TerrainRegion outside(fixture.allocator);
    REQUIRE(!outside.HasWorld());

    PropertyPathBuffer inherited;
    PropertyPathBuffer overridable;
    PropertyPathBuffer owner;
    REQUIRE(LockParse(fixture, "maxLodLevel", inherited));
    REQUIRE(LockParse(fixture, "castShadow", overridable));
    REQUIRE(LockParse(fixture, "terrain", owner));
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(outside.CanEdit(
            EditQuery{inherited.View().steps[0].fieldId, inherited.View(), origin}));
        CHECK(!outside.CanEdit(
            EditQuery{overridable.View().steps[0].fieldId, overridable.View(), origin}));
        CHECK(outside.CanEdit(EditQuery{owner.View().steps[0].fieldId, owner.View(), origin}));
    }

    for (const EditOrigin origin : LockPassingOrigins) {
        CHECK(outside.CanEdit(
            EditQuery{overridable.View().steps[0].fieldId, overridable.View(), origin}));
    }

    REQUIRE(outside.overriddenSharedProperties.TryPushBack(fixture.Intern("castShadow")));
    CHECK(outside.CanEdit(
        EditQuery{overridable.View().steps[0].fieldId, overridable.View(), EditOrigin::User}));
    CHECK(logs.Errors() == 0);
    REQUIRE(fixture.world->Shutdown());
}

// 이름 pool 없는 World: 마커가 없으면 로그 없이 잠그고, 마커가 있으면(다른 pool의 이름) 대조할 수
// 없어 잠그고 Error 로그를 남긴다.
TEST(Terrain_RegionEditLockWithoutNamePool) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor, true, false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Objects().Names() == nullptr);
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(region);

    PropertyPathBuffer holdout;
    REQUIRE(LockParse(fixture, "holdout", holdout));
    const ObjectHandle targets[] = {region.Value()};
    CHECK(LockAnswers(world, targets, holdout, LockSourcedOrigins, 0));
    CHECK(logs.Errors() == 0);

    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        return value.overriddenSharedProperties.TryPushBack(fixture.Intern("holdout"));
    }));
    auto refused = CanEditTargets(world.Objects(), world.Access(), targets, holdout.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 0);
    CHECK(logs.Errors() == 1);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_region_edit_lock_tests_file
