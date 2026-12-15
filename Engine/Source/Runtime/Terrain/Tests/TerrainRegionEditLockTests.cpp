// 지형 region 편집 잠금 시험이다(Docs/Design/Terrain 2.2절 TN2b2b2·12장): 상속 필드와 표지 없는
// 덮어쓰기 가능 필드는 User·Tool 편집을 거부하고 Propagation·undo는 받는다, 표지를 붙이면 허용·떼면
// 다시 거부, 공유 속성 밖 필드 허용, CanEditTargets 기본 User, 주인 Terrain은 잠기지 않음, World 밖
// region은 모두 허용, 표 항목마다 필드 id 조회 왕복.
#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_region_edit_lock_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr int64 LockEditedMaxLod = 4;
// 잠금이 보는 출처(User·Tool)와 보지 않는 출처다.
constexpr EditOrigin LockSourcedOrigins[] = {EditOrigin::User, EditOrigin::Tool};
constexpr EditOrigin LockPassingOrigins[] = {EditOrigin::Propagation, EditOrigin::Undo};

// region 형의 최상위 필드 경로다.
bool LockParse(TerrainTestWorld& fixture, TypeId type, const char* name,
               PropertyPathBuffer& path) noexcept {
    auto lease = fixture.types.Acquire(type);
    return lease && ParsePropertyPath(lease.Value(), StringView(name), path).IsOk();
}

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

} // namespace

// 상속 필드(maxLodLevel)는 User·Tool 편집이 Unsupported이고 아무것도 쓰지 않는다. Propagation
// 편집은 쓰이고 undo가 되돌린다. 주인 Terrain의 같은 필드는 User 편집이 쓰인다.
TEST(Terrain_RegionEditLockInherited) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);

    PropertyPathBuffer path;
    REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), "maxLodLevel", path));
    const FieldValue edited = LockInt(fixture.allocator, LockEditedMaxLod);
    const ObjectHandle targets[] = {region.Value()};
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(EditField(world.Objects(), world.Access(), targets, path.View(), edited,
                        EditChangeKind::Committed, origin)
                  .Error() == ErrorCode::Unsupported);
    }

    auto refused = CanEditTargets(world.Objects(), world.Access(), targets, path.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 0);
    CHECK(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { CHECK(value.maxLodLevel == -1); }));

    // 주인 → region 복사는 받는다.
    const Guid lodField = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), lodField, before));
    auto propagated = EditField(world.Objects(), world.Access(), targets, path.View(), edited,
                                EditChangeKind::Committed, EditOrigin::Propagation);
    REQUIRE(propagated);
    CHECK(propagated.Value().written == 1);
    auto allowed = CanEditTargets(world.Objects(), world.Access(), targets, path.View(),
                                  EditOrigin::Propagation);
    REQUIRE(allowed);
    CHECK(allowed.Value() == NoTargetIndex);

    // undo는 잠금을 거치지 않는다.
    const Guid fields[] = {lodField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {region.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    CHECK(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { CHECK(value.maxLodLevel == -1); }));

    // 주인은 잠그지 않는다(UE GetLandscapeActor() == this).
    const ObjectHandle owners[] = {terrain.Value()};
    auto owned = EditField(world.Objects(), world.Access(), owners, path.View(), edited,
                           EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(owned);
    CHECK(owned.Value().written == 1);

    // 상속 필드 복사는 잠금과 관계없이 주인 값을 쓴다.
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), targets);
    REQUIRE(copied);
    CHECK(copied.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.maxLodLevel == LockEditedMaxLod);
    }));
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 덮어쓰기 가능 필드(holdout)는 표지가 없으면 User·Tool 편집이 거부되고, 토글로 붙이면 받으며, 떼면
// 주인 값으로 돌아가 다시 거부된다. 공유 속성 밖 필드(terrain)는 늘 받는다. 여러 region 중 하나만
// 표시했으면 CanEditTargets가 표시하지 않은 region의 색인을 낸다.
TEST(Terrain_RegionEditLockOverridable) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    auto other = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region && other);

    PropertyPathBuffer holdout;
    PropertyPathBuffer owner;
    REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), "holdout", holdout));
    REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), "terrain", owner));
    const FieldValue on = LockBool(fixture.allocator, true);
    const ObjectHandle targets[] = {region.Value()};
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(EditField(world.Objects(), world.Access(), targets, holdout.View(), on,
                        EditChangeKind::Committed, origin)
                  .Error() == ErrorCode::Unsupported);
    }

    for (const EditOrigin origin : LockPassingOrigins) {
        auto passing =
            CanEditTargets(world.Objects(), world.Access(), targets, holdout.View(), origin);
        REQUIRE(passing);
        CHECK(passing.Value() == NoTargetIndex);
    }

    auto ownerField = CanEditTargets(world.Objects(), world.Access(), targets, owner.View());
    REQUIRE(ownerField);
    CHECK(ownerField.Value() == NoTargetIndex);

    // 붙이면 받는다.
    REQUIRE(SetTerrainSharedPropertyOverride(world, terrain.Value(), targets, "holdout", true,
                                             EditOrigin::User));
    for (const EditOrigin origin : LockSourcedOrigins) {
        auto allowed =
            CanEditTargets(world.Objects(), world.Access(), targets, holdout.View(), origin);
        REQUIRE(allowed);
        CHECK(allowed.Value() == NoTargetIndex);
    }

    auto edited = EditField(world.Objects(), world.Access(), targets, holdout.View(), on,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);

    // 둘 중 표시하지 않은 region의 색인이 거부다.
    const ObjectHandle both[] = {region.Value(), other.Value()};
    auto mixed = CanEditTargets(world.Objects(), world.Access(), both, holdout.View());
    REQUIRE(mixed);
    CHECK(mixed.Value() == 1);

    // 떼면 주인 값으로 돌아가고 다시 잠긴다.
    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), targets, "holdout",
                                                     false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(!value.holdout);
        CHECK(value.overriddenSharedProperties.IsEmpty());
    }));
    auto relocked = CanEditTargets(world.Objects(), world.Access(), targets, holdout.View());
    REQUIRE(relocked);
    CHECK(relocked.Value() == 0);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// World 밖 region(원형 — UE IsTemplate)은 어느 필드·출처든 받는다. hook을 직접 묻는다.
TEST(Terrain_RegionEditLockOutsideWorld) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    TerrainRegion outside(fixture.allocator);
    REQUIRE(!outside.HasWorld());

    PropertyPathBuffer inherited;
    PropertyPathBuffer overridable;
    REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), "maxLodLevel", inherited));
    REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), "castShadow", overridable));
    for (const EditOrigin origin : LockSourcedOrigins) {
        CHECK(outside.CanEdit(
            EditQuery{inherited.View().steps[0].fieldId, inherited.View(), origin}));
        CHECK(outside.CanEdit(
            EditQuery{overridable.View().steps[0].fieldId, overridable.View(), origin}));
    }

    CHECK(logs.Errors() == 0);
    REQUIRE(fixture.world->Shutdown());
}

// 표 항목마다 region 형의 필드 id가 그 항목으로 돌아온다. 공유 속성이 아닌 필드와 빈 id는 없다.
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
        REQUIRE(LockParse(fixture, ObjectTypeIdOf<TerrainRegion>(), name, path));
        CHECK(FindTerrainSharedPropertyByField(path.View().steps[0].fieldId) == nullptr);
    }

    CHECK(FindTerrainSharedPropertyByField(Guid{}) == nullptr);
    REQUIRE(fixture.world->Shutdown());
}
#endif

} // namespace rocks::test::terrain_region_edit_lock_tests_file
