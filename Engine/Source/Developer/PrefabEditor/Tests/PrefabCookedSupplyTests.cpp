#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabCookedSupply.h>
#include <TestSupport/Test.h>

// Tryout의 배치 원형 공급 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절): 맞춘 배치가
// 레벨 배치 쿠커의 결과와 같음, EditorOnly 노드 없이 펼치기, 낡은 override, prefab 편집 따라가기,
// 클래스 목록, 이름 pool 거부.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::prefab_level_cook_test::cooked_supply_tests_file {

using layered_test::LogCount;

namespace {

constexpr uint64 TryoutSalt = 61;

bool SameAddresses(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.archetypeNodes != right.archetypeNodes ||
        left.addresses.Size() != right.addresses.Size()) {
        return false;
    }

    for (usize index = 0; index < left.addresses.Size(); ++index) {
        if (left.addresses[index].node != right.addresses[index].node ||
            !(left.addresses[index].instancePath == right.addresses[index].instancePath)) {
            return false;
        }
    }

    return true;
}

bool SameValues(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.values.Size() != right.values.Size() || left.keys.Size() != right.keys.Size()) {
        return false;
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        const PrefabValueOverride& one = left.values[index];
        const PrefabValueOverride& other = right.values[index];
        if (one.address != other.address || one.wireType != other.wireType ||
            !(one.path == other.path) || !(one.payload == other.payload)) {
            return false;
        }
    }

    for (usize index = 0; index < left.keys.Size(); ++index) {
        const PrefabKeyOverride& one = left.keys[index];
        const PrefabKeyOverride& other = right.keys[index];
        if (one.address != other.address || one.removed != other.removed ||
            !(one.path == other.path) || !(one.key == other.key) || !(one.value == other.value)) {
            return false;
        }
    }

    return true;
}

bool SameNodes(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    if (left.added.Size() != right.added.Size() || !(left.removed == right.removed) ||
        left.typeVersions.Size() != right.typeVersions.Size()) {
        return false;
    }

    for (usize index = 0; index < left.added.Size(); ++index) {
        const PrefabAddedNode& one = left.added[index];
        const PrefabAddedNode& other = right.added[index];
        if (one.kind != other.kind || one.parent != other.parent || one.type != other.type ||
            !(one.name == other.name) || !(one.record == other.record) ||
            one.prefab.asset != other.prefab.asset) {
            return false;
        }
    }

    for (usize index = 0; index < left.typeVersions.Size(); ++index) {
        if (left.typeVersions[index].type != right.typeVersions[index].type) {
            return false;
        }
    }

    return true;
}

bool SamePlacement(const PrefabPlacement& left, const PrefabPlacement& right) noexcept {
    return left.baseRevision == right.baseRevision && left.layerRevisions == right.layerRevisions &&
           SameAddresses(left.overrides, right.overrides) &&
           SameValues(left.overrides, right.overrides) &&
           SameNodes(left.overrides, right.overrides);
}

// 쿠킹 모양 공급을 쓰는 Tryout World와 레벨 하나다.
struct TryoutSide {
    explicit TryoutSide(PlacementScene& owner) noexcept
        : scene(owner), types{PrefabSubsystem::Type()} {
    }

    ~TryoutSide() {
        if (world != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    bool Start() noexcept {
        scene.worldSubsystems = types;
        scene.worldNames = scene.set->Registry().Names();
        world = scene.MakeWorld("CookedSupply", TryoutSalt, WorldKind::Tryout);
        scene.worldSubsystems = {};
        scene.worldNames = nullptr;
        prefabs = world != nullptr ? world->GetSubsystem<PrefabSubsystem>() : nullptr;
        if (prefabs == nullptr) {
            return false;
        }

        auto made = UniquePtr<PrefabCookedSupply>::TryMake(scene.env.allocator, scene.env.allocator,
                                                           *scene.set);
        auto opened = world->CreateLevel("Tryout");
        if (!made || !opened) {
            return false;
        }

        level = opened.Value();
        supply = made.Value().Get();
        return prefabs->UseSupply(Move(made.Value())).IsOk();
    }

    // 펼친 첫 Actor다(실패면 null).
    ObjectHandle Spawn(const PrefabPlacement& placement) noexcept {
        auto spawned = SpawnPrefabPlacement(*prefabs->Placements(), level, placement);
        const PrefabInstanceRecord* record =
            spawned ? prefabs->Prefabs()->FindInstance(spawned.Value()) : nullptr;
        return record != nullptr && !record->actors.IsEmpty() ? record->actors[0] : ObjectHandle{};
    }

    PlacementScene& scene;
    WorldSubsystemType types[1];
    UniquePtr<World> world;
    PrefabSubsystem* prefabs = nullptr;
    PrefabCookedSupply* supply = nullptr;
    ObjectHandle level{};
};

// 저장한 배치를 레벨 배치 쿠커와 공급이 저마다 맞추고, 둘이 같은지 본다. 맞춘 것을 다시 맞추면
// 그대로다.
void CheckAdaptEqualsCooker(PlacementScene& scene) noexcept {
    InstancedStruct<> saved;
    REQUIRE(SavedPlacement(scene, saved));
    auto copied = saved.TryClone(scene.env.allocator);
    REQUIRE(copied);

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    CookCall call(scene, out);
    REQUIRE(call.Prepare(LevelId));
    REQUIRE(cook.prefab.CookPlacement(call.context, saved));
    const PrefabPlacement& cooked = *saved.Get<PrefabPlacement>();

    TryoutSide side(scene);
    REQUIRE(side.Start());
    PrefabPlacement& adapted = *copied.Value().Get<PrefabPlacement>();
    CHECK(!SamePlacement(adapted, cooked));
    AssetDiagnostic failure;
    REQUIRE(side.supply->Adapt(adapted, &failure));
    CHECK(SamePlacement(adapted, cooked));
    REQUIRE(side.supply->Adapt(adapted, &failure));
    CHECK(SamePlacement(adapted, cooked));
    CHECK(!side.Spawn(cooked).IsNull());
}

} // namespace

TEST(PrefabCookedSupply_AdaptEqualsTheCooker) {
    {
        PlacementScene scene("cooked-supply-dropped");
        REQUIRE(scene.ready);
        REQUIRE(AuthorMarkedPrefab(scene, false, true));
        REQUIRE(SaveDroppedOverridesLevel(scene));
        CheckAdaptEqualsCooker(scene);
    }

    // override가 더한 중첩 prefab의 키와 노드도 맞춘다.
    PlacementScene scene("cooked-supply-nested");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene));
    Guid holderNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
    const Guid lampNode = EntityOf(*scene.author, scene.authored);
    REQUIRE(SaveNestedPlacementLevel(scene, PrefabId, lampNode, true, false));
    CheckAdaptEqualsCooker(scene);
}

// Tryout은 쿠킹 구성이고 EditorOnly 노드가 없다. 부른 쪽의 배치 기록은 그대로다.
TEST(PrefabCookedSupply_ExpandsWithoutEditorOnlyNodes) {
    PlacementScene scene("cooked-supply-expand");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene, false, true));
    REQUIRE(SaveDroppedOverridesLevel(scene));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    const PrefabPlacement& placement = *element.Get<PrefabPlacement>();
    const ContentHash savedRevision = placement.baseRevision;
    const usize savedNodes = placement.overrides.added.Size();

    TryoutSide side(scene);
    REQUIRE(side.Start());
    CHECK(side.prefabs->Prefabs()->Configuration() == ClassDefaultsConfiguration::Cooked);
    LogCount stale("PrefabPlacementRevisionChanged");
    REQUIRE(stale.started);
    const ObjectHandle actor = side.Spawn(placement);
    REQUIRE(!actor.IsNull());
    CHECK(stale.Count() == 0);
    CHECK(!PartOf(*side.world, actor).IsNull());
    CHECK(FindComponent<EditorValueScene>(*side.world, actor).IsNull());
    CHECK(FindComponent<EditorMarkerScene>(*side.world, actor).IsNull());
    CHECK(!FindComponent<AssetValueScene>(*side.world, actor).IsNull());
    CHECK(placement.baseRevision == savedRevision);
    CHECK(placement.overrides.added.Size() == savedNodes);
}

// 쿠킹은 고아 override를 거부하지만 Tryout은 나머지를 펼친다.
TEST(PrefabCookedSupply_StaleOverrideStillExpands) {
    PlacementScene scene("cooked-supply-orphan");
    REQUIRE(scene.ready);
    PrefabPlacement placement(scene.env.allocator);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
    }

    REQUIRE(MakeSoftOrphanSet(FixedId(BaseId), placement.overrides));
    TryoutSide side(scene);
    REQUIRE(side.Start());
    Array<PrefabOverrideIssue> issues(scene.env.allocator);
    auto spawned =
        SpawnPrefabPlacement(*side.prefabs->Placements(), side.level, placement, &issues);
    REQUIRE(spawned);
    REQUIRE(!issues.IsEmpty());
    CHECK(issues[0].code == AssetDiagnosticCode::PrefabOverrideOrphaned);
    CHECK(side.prefabs->Prefabs()->InstanceCount() == 1);
}

// prefab을 고치면 다음에 펼치는 배치가 새 값을 쓴다. 저장한 revision이 낡은 배치는 알린다.
TEST(PrefabCookedSupply_FollowsPrefabEdits) {
    PlacementScene scene("cooked-supply-edit");
    REQUIRE(scene.ready);
    PrefabPlacement placement(scene.env.allocator);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
    }

    TryoutSide side(scene);
    REQUIRE(side.Start());
    const ObjectHandle first = side.Spawn(placement);
    REQUIRE(!first.IsNull());
    CHECK(PartSetting(*side.world, first) != RevisedSetting);

    REQUIRE(SetPartSetting(*scene.author, scene.authored, RevisedSetting));
    REQUIRE(scene.SaveAuthored());
    LogCount stale("PrefabPlacementRevisionChanged");
    REQUIRE(stale.started);
    placement.instanceGuid = SecondInstance;
    const ObjectHandle second = side.Spawn(placement);
    REQUIRE(!second.IsNull());
    CHECK(PartSetting(*side.world, second) == RevisedSetting);
    CHECK(stale.Count() == 1);
}

TEST(PrefabCookedSupply_ListsTypesAndChecksNames) {
    PlacementScene scene("cooked-supply-types");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene));
    TryoutSide side(scene);
    REQUIRE(side.Start());
    Array<TypeId> types(scene.env.allocator);
    REQUIRE(side.supply->AppendClassTypes(FixedId(PrefabId), types));
    bool hasActor = false;
    bool hasEditorOnly = false;
    for (const TypeId& type : types) {
        hasActor = hasActor || type == GeneratedType<SubobjectActor>::Id();
        hasEditorOnly = hasEditorOnly || type == GeneratedType<EditorValueScene>::Id();
    }

    CHECK(hasActor && !hasEditorOnly);
    CHECK(!side.supply->AppendClassTypes(FixedId(MissingPrefabId), types));

    // 묶기 전에는 쓰지 못하고, 이름 pool이 다르면 묶지 않는다.
    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabCookedSupply loose(scene.env.allocator, *scene.set);
    CHECK(loose.AppendClassTypes(FixedId(PrefabId), types).Error() == ErrorCode::WrongContext);
    CHECK(loose.Bind(cache, scene.env.types, &scene.names).Error() == ErrorCode::InvalidArgument);
    CHECK(loose.Bind(cache, scene.env.types, nullptr).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::prefab_level_cook_test::cooked_supply_tests_file

#endif
