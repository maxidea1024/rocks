#include <AssetRuntime/PackageReader.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementEntityValues.h>
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"
#include "PrefabPlacementPairSupport.h"

// 배치 override payload 안 SoftEntityId 값의 entityLevels 행 시험이다(Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4, LevelPackage 4.4절): 레벨 L에 원형(SubobjectActor·
// SaveActor 두 root) 인스턴스 A·B·C와 keeper Actor를 두고 둘째 레벨 R에 Actor를 둔다. A의
// SaveActor override는 R Actor(다른 Level 값), B의 SaveActor override는 B 자신의
// SubobjectActor(배치 지역 값), C의 SaveActor override는 keeper(같은 Level 값)를 가리킨다. 저장은
// 다른 Level 값에만 행을 만들고, 대상이 상주하지 않으면 이전 행을 이어 쓰며, 쿠킹이 그 행을 남긴다.
namespace rocks::prefab_placement_entity_row_tests_file {

using namespace prefab_placement_test;
using namespace prefab_level_cook_test;
using layered_test::LogCount;

namespace {

constexpr uint64 RowOtherLevelId = 5731;
constexpr const char* RowOtherLevelPath = "/Game/Maps/RowOther";
// 어느 레벨에도 없는 Entity다(대상 레벨 모름 경고).
constexpr Guid RowUnknownEntity{0x524f5755ull, 1};
constexpr double RowSecondY = 200.0;
constexpr double RowThirdY = 400.0;
// 대상 레벨 모름 경고 문구다(LevelAssetsEditor PrepareLevelSave).
constexpr const char* RowUnresolvedNeedle = "is not loaded and has no saved level";
// hook 없음 경고 문구다(LevelAssetsEditor CollectLevelPlacementEntityValues).
constexpr const char* RowNoEntityHookNeedle = "have no entity value hook";

// 장면이 쓰는 Entity 값이다.
struct RowEntities {
    Guid other{};
    Guid keeper{};
    Guid local{};
};

// 열린 id 레벨 패키지의 entityLevels 행 수와 첫 행이다.
struct RowsView {
    usize count = 0;
    Guid entity{};
    AssetId level{};
};

RowsView RowsOfLevel(EditorPackageSet& set, uint64 id) noexcept {
    if (!set.Open(FixedId(id))) {
        return RowsView{};
    }

    const EditorPackageInfo* info = set.Find(FixedId(id));
    auto representative = info != nullptr
                              ? set.Registry().FindChild(set.Access(), info->package, StringView())
                              : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    const LevelAsset* asset =
        representative ? Pointer<LevelAsset>(set.Registry(), representative.Value()) : nullptr;
    if (asset == nullptr) {
        return RowsView{};
    }

    RowsView view;
    view.count = asset->entityLevels.Size();
    if (view.count != 0) {
        view.entity = asset->entityLevels[0].entity;
        view.level = asset->entityLevels[0].level.asset;
    }

    return view;
}

// 원형을 두 root로 다시 저장하고 R 레벨 패키지를 만든다(EditorSide보다 먼저).
bool PrepareRowScene(PlacementScene& scene) noexcept {
    auto path = ParseLogicalPath(scene.env.allocator, RowOtherLevelPath);
    return SavePairPrefab(scene) && path &&
           NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                         FixedId(RowOtherLevelId))
               .IsOk();
}

// side에 L을 열어 A·B·C·keeper를 두고 R을 열어 Actor를 둔 뒤 override 값을 걸고 L·R을 저장한다.
bool BuildRowLevels(PlacementScene& scene, EditorSide& side, RowEntities& out) noexcept {
    if (!side.Open()) {
        return false;
    }

    auto a = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto b = side.Place(SecondInstance, At(FirstX, RowSecondY, 0.0));
    auto c = side.Place(ThirdInstance, At(FirstX, RowThirdY, 0.0));
    if (!a || !b || !c) {
        return false;
    }

    const ExpandedPair pairA = PairOf(side, a.Value());
    const ExpandedPair pairB = PairOf(side, b.Value());
    const ExpandedPair pairC = PairOf(side, c.Value());
    if (pairA.save.IsNull() || pairB.save.IsNull() || pairB.subobject.IsNull() ||
        pairC.save.IsNull()) {
        return false;
    }

    World& world = *side.world;
    SpawnParams keeperParams;
    keeperParams.level = side.level;
    auto keeper = world.SpawnActor<SaveActor>(keeperParams);
    auto other = OpenLevel(scene.env.allocator, *scene.set, world, FixedId(RowOtherLevelId));
    if (!keeper || !other) {
        return false;
    }

    SpawnParams otherParams;
    otherParams.level = other.Value().level;
    auto actor = world.SpawnActor<SaveActor>(otherParams);
    if (!actor) {
        return false;
    }

    out.other = world.GetEntityId(actor.Value());
    out.keeper = world.GetEntityId(keeper.Value());
    out.local = EntityOf(world, pairB.subobject);
    if (!SetTarget(world, pairA.save, out.other) || !SetTarget(world, pairB.save, out.local) ||
        !SetTarget(world, pairC.save, out.keeper)) {
        return false;
    }

    auto saved = side.Save();
    return saved && saved.Value().unresolvedEntityLevels == 0 &&
           SaveLevel(scene.env.allocator, *scene.set, scene.lock, world, other.Value().level,
                     FixedId(RowOtherLevelId))
               .IsOk();
}

// 쿠킹 패키지 의존 표에 asset이 kind로 있는가.
bool RowCookDependsOn(const PackageContents& contents, uint64 asset,
                      PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

} // namespace

// 저장(4.4절 채우기): 다른 Level payload 값에만 행이 생기고(지역 값·같은 Level 값은 없음), R이
// 상주하지 않는 World에서 다시 저장하면 이전 행을 이어 쓰며, 어느 레벨에도 없는 값은 경고 한 번과
// unresolvedEntityLevels 1이고 행이 없다.
TEST(PrefabPlacement_SavePayloadEntityRows) {
    PlacementScene scene("prefab-placement-entity-rows");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    RowEntities entities;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(41));
        REQUIRE(BuildRowLevels(scene, side, entities));
    }

    const RowsView saved = RowsOfLevel(*scene.set, LevelId);
    CHECK(saved.count == 1);
    CHECK(saved.entity == entities.other && saved.level == FixedId(RowOtherLevelId));

    EditorSide side(scene);
    REQUIRE(side.Start(42));
    REQUIRE(side.Open());
    {
        LogCount unresolved(RowUnresolvedNeedle);
        REQUIRE(unresolved.started);
        auto again = side.Save();
        REQUIRE(again);
        CHECK(again.Value().unresolvedEntityLevels == 0);
        CHECK(unresolved.Count() == 0);
    }

    const RowsView kept = RowsOfLevel(*scene.set, LevelId);
    CHECK(kept.count == 1);
    CHECK(kept.entity == entities.other && kept.level == FixedId(RowOtherLevelId));

    const PrefabInstanceId a = side.prefabs->FindInstanceByGuid(FirstInstance);
    const ExpandedPair pairA = PairOf(side, a);
    REQUIRE(!pairA.save.IsNull());
    REQUIRE(SetTarget(*side.world, pairA.save, RowUnknownEntity));
    {
        LogCount unresolved(RowUnresolvedNeedle);
        REQUIRE(unresolved.started);
        auto unknown = side.Save();
        REQUIRE(unknown);
        CHECK(unknown.Value().unresolvedEntityLevels == 1);
        CHECK(unresolved.Count() == 1);
    }

    CHECK(RowsOfLevel(*scene.set, LevelId).count == 0);
}

// 배치 Entity 값 hook: 값과 배치 노드 꼴(placed = PrefabInstanceEntity(instanceGuid, entityFrame,
// 값))을 낸다. hook 없는 표·null 표는 타입마다 Warning과 빈 결과, 두 번 등록은 AlreadyExists,
// collect null은 InvalidArgument다.
TEST(PrefabPlacement_EntityValueHookCollects) {
    PlacementScene scene("prefab-placement-entity-hook");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    EditorSide side(scene);
    REQUIRE(side.Start(43));
    RowEntities entities;
    REQUIRE(BuildRowLevels(scene, side, entities));
    Allocator& allocator = scene.env.allocator;

    const auto collect = [&](const AssetTypeHookTable* table,
                             Array<LevelPlacementEntityValue>& out) noexcept {
        return side.world->With<Level>(side.level, [&](Level& owner) noexcept -> Result<void> {
            return CollectLevelPlacementEntityValues(allocator, table, owner.Placements(), out);
        });
    };
    // 배치 instance의 entityFrame으로 센 노드 꼴이다.
    const auto placedOf = [&](Guid instance, Guid value) noexcept {
        auto placed = side.world->With<Level>(side.level, [&](Level& owner) noexcept {
            for (const InstancedStruct<>& element : owner.Placements()) {
                const PrefabPlacement* placement = element.Get<PrefabPlacement>();
                if (placement != nullptr && placement->instanceGuid == instance) {
                    return PrefabInstanceEntity(instance, placement->entityFrame.View(), value);
                }
            }

            return Guid{};
        });
        return placed ? placed.Value() : Guid{};
    };

    Array<LevelPlacementEntityValue> values(allocator);
    REQUIRE(collect(&scene.hooks, values));
    CHECK(values.Size() == 3);
    bool other = false;
    bool local = false;
    bool keeper = false;
    for (const LevelPlacementEntityValue& value : values) {
        other = other || (value.value == entities.other &&
                          value.placed == placedOf(FirstInstance, entities.other));
        // 지역 값의 노드 꼴이 B의 펼친 SubobjectActor다.
        local = local || (value.placed == entities.local &&
                          value.placed == placedOf(SecondInstance, value.value));
        keeper = keeper || (value.value == entities.keeper &&
                            value.placed == placedOf(ThirdInstance, entities.keeper));
    }

    CHECK(other);
    CHECK(local);
    CHECK(keeper);

    {
        LogCount warnings(RowNoEntityHookNeedle);
        REQUIRE(warnings.started);
        AssetTypeHookTable empty(allocator, scene.env.types);
        Array<LevelPlacementEntityValue> none(allocator);
        REQUIRE(collect(&empty, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 1);
        REQUIRE(collect(nullptr, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 2);
    }

    auto again = RegisterPrefabPlacementEntityValues(scene.hooks);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    const LevelPlacementEntityValuesHook emptyHook{};
    auto invalid = RegisterLevelPlacementEntityValues(
        scene.hooks, GeneratedType<PrefabPlacement>::Id(), emptyHook);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

// 쿠킹: 배치 payload 값만 R Actor를 가리키는 레벨을 쿠킹하면 그 행이 남아 쿠킹 패키지가 R을 Soft로
// 의존한다(Cooked 본문 crossLevelEntities에는 그 값이 없다 — 행은 payload 값으로 남는다).
TEST(LevelCook_PlacementPayloadEntityRowKept) {
    PlacementScene scene("level-cook-payload-entity-row");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    {
        EditorSide side(scene);
        REQUIRE(side.Start(44));
        RowEntities entities;
        REQUIRE(BuildRowLevels(scene, side, entities));
    }

    REQUIRE(RowsOfLevel(*scene.set, LevelId).count == 1);
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.warnings.IsEmpty());

    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(RowCookDependsOn(contents.Value(), RowOtherLevelId, PackageDependencyKind::Soft));
}

} // namespace rocks::prefab_placement_entity_row_tests_file
