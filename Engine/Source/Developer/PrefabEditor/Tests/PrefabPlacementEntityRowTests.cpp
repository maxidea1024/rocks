#include <AssetRuntime/PackageReader.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementEntityValues.h>
#include <World/SoftEntityId.generated.h>
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"
#include "PrefabPlacementPairSupport.h"

// 배치 override payload 안 SoftEntityId 값의 entityLevels 행 시험이다(Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4, LevelPackage 4.4절): 레벨 L에 원형(SubobjectActor·
// SaveActor 두 root) 인스턴스 A·B·C와 keeper Actor를 두고 둘째 레벨 R에 Actor를 둔다. A의
// SaveActor override는 R Actor(다른 Level 값), B의 SaveActor override는 B 자신의
// SubobjectActor(배치 지역 값), C의 SaveActor override는 keeper(같은 Level 값)를 가리킨다. 저장은
// 다른 Level 값에만 행을 만들고, 대상이 상주하지 않으면 이전 행을 이어 쓰며, 쿠킹이 그 행을 남긴다.
// 합치기 장면은 keeper의 리플렉션 값도 R Actor를 가리키고 넷째 인스턴스 D가 R의 둘째 Actor를
// 가리킨다.
namespace rocks::prefab_placement_entity_row_tests_file {

using namespace prefab_placement_test;
using namespace prefab_level_cook_test;
using layered_test::LogCount;

namespace {

constexpr uint64 RowOtherLevelId = 5731;
constexpr const char* RowOtherLevelPath = "/Game/Maps/RowOther";
// 합치기 장면의 넷째 배치 인스턴스다.
constexpr Guid RowFourthInstance{0x504c4143ull, 4};
// 어느 레벨에도 없는 Entity다(대상 레벨 모름 경고).
constexpr Guid RowUnknownEntity{0x524f5755ull, 1};
constexpr double RowSecondY = 200.0;
constexpr double RowThirdY = 400.0;
constexpr double RowFourthY = 600.0;
// 장면이 읽는 entityLevels 행 수의 상한이다.
constexpr usize RowViewCapacity = 4;
// 실패하는 hook이 돌려주는 오류다.
constexpr ErrorCode RowHookFailure = ErrorCode::CorruptData;
// 대상 레벨 모름 경고 문구다(LevelAssetsEditor PrepareLevelSave).
constexpr const char* RowUnresolvedNeedle = "is not in a loaded level and has no saved level";
// hook 없음 경고 문구다(LevelAssetsEditor CollectLevelPlacementEntityValues).
constexpr const char* RowNoEntityHookNeedle = "have no entity value hook";
// hook 실패 Error 문구다(LevelAssetsEditor CollectLevelPlacementEntityValues).
constexpr const char* RowHookFailedNeedle = "Level placement entity value hook for type";
// 쿠킹 재인코드의 값 모으기 실패 Error 문구다(LevelAssetsEditor RecodeLevelBodyCooked).
constexpr const char* RowCookCollectNeedle = "placement references could not be collected";

// 장면 모양이다.
enum class RowShape : uint8 {
    // A·B·C와 keeper(리플렉션 값 없음)다.
    Basic,
    // Basic에 keeper → R Actor 리플렉션 값과 D → R 둘째 Actor payload 값을 더한다.
    Merged,
};

// 장면이 쓰는 Entity 값이다.
struct RowEntities {
    Guid other{};
    Guid second{};
    Guid keeper{};
    Guid local{};
};

// 열린 id 레벨 패키지의 entityLevels 행(앞 RowViewCapacity개)이다.
struct RowsView {
    usize count = 0;
    Guid entity[RowViewCapacity]{};
    AssetId level[RowViewCapacity]{};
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
    for (usize index = 0; index < view.count && index < RowViewCapacity; ++index) {
        view.entity[index] = asset->entityLevels[index].entity;
        view.level[index] = asset->entityLevels[index].level.asset;
    }

    return view;
}

// (high, low) 사전 순이다(LevelAssetsEditor level_entity_order::Less와 같은 순서).
bool RowEntityLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 합치기 장면의 행이 (R Actor, R)·(R 둘째 Actor, R) 둘이고 정렬되어 있는가.
bool RowsAreMergedPair(const RowsView& rows, const RowEntities& entities) noexcept {
    if (rows.count != 2 || rows.level[0] != FixedId(RowOtherLevelId) ||
        rows.level[1] != FixedId(RowOtherLevelId)) {
        return false;
    }

    const bool pair = (rows.entity[0] == entities.other && rows.entity[1] == entities.second) ||
                      (rows.entity[0] == entities.second && rows.entity[1] == entities.other);
    return pair && RowEntityLess(rows.entity[0], rows.entity[1]);
}

// 원형을 두 root로 다시 저장하고 R 레벨 패키지를 만든다(EditorSide보다 먼저).
bool PrepareRowScene(PlacementScene& scene) noexcept {
    auto path = ParseLogicalPath(scene.env.allocator, RowOtherLevelPath);
    return SavePairPrefab(scene) && path &&
           NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                         FixedId(RowOtherLevelId))
               .IsOk();
}

// Merged 모양의 나머지다: D를 두고 R에 둘째 Actor를 두어 D가 가리키게 하고 keeper가 R Actor를
// 리플렉션 값으로 가리키게 한다.
bool AddMergedRows(EditorSide& side, ObjectHandle otherLevel, ObjectHandle keeper,
                   RowEntities& out) noexcept {
    auto d = side.Place(RowFourthInstance, At(FirstX, RowFourthY, 0.0));
    if (!d) {
        return false;
    }

    const ExpandedPair pairD = PairOf(side, d.Value());
    World& world = *side.world;
    SpawnParams params;
    params.level = otherLevel;
    auto second = world.SpawnActor<SaveActor>(params);
    if (pairD.save.IsNull() || !second) {
        return false;
    }

    out.second = world.GetEntityId(second.Value());
    return SetTarget(world, pairD.save, out.second) && SetTarget(world, keeper, out.other);
}

// side에 L을 열어 A·B·C·keeper를 두고 R을 열어 Actor를 둔 뒤 override 값을 걸고 L·R을 저장한다.
bool BuildRowLevels(PlacementScene& scene, EditorSide& side, RowEntities& out,
                    RowShape shape = RowShape::Basic) noexcept {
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
    auto other =
        OpenLevel(scene.env.allocator, *scene.set, world, FixedId(RowOtherLevelId), nullptr, false);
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

    if (shape == RowShape::Merged &&
        !AddMergedRows(side, other.Value().level, keeper.Value(), out)) {
        return false;
    }

    auto saved = side.Save();
    return saved && saved.Value().unresolvedEntityLevels == 0 &&
           SaveLevel(scene.env.allocator, *scene.set, scene.lock, world, other.Value().level,
                     FixedId(RowOtherLevelId))
               .IsOk();
}

// sync 없는 World로 L을 열어 모든 배치의 prefab을 없는 MissingPrefabId로 바꿔 저장한다(배치
// 기록·override는 그대로 — 다음에 열면 펼치지 못해 보관된다).
bool RewriteRowPlacementsMissing(PlacementScene& scene, uint64 salt) noexcept {
    EditorSide raw(scene);
    if (!raw.Start(salt, false) || !raw.Open()) {
        return false;
    }

    Allocator& allocator = scene.env.allocator;
    Array<InstancedStruct<>> placements(allocator);
    auto copied = raw.world->With<Level>(raw.level, [&](Level& owner) noexcept {
        for (const InstancedStruct<>& element : owner.Placements()) {
            auto copy = element.TryClone(allocator);
            PrefabPlacement* placement = copy ? copy.Value().Get<PrefabPlacement>() : nullptr;
            if (placement == nullptr ||
                !placement->prefab.TryAssign(FixedId(MissingPrefabId), StringView()) ||
                !placements.TryPushBack(Move(copy.Value()))) {
                return false;
            }
        }

        return true;
    });
    return copied && copied.Value() &&
           raw.world->SetLevelPlacements(raw.level, Move(placements)).IsOk() && raw.Save().IsOk();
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

// 늘 실패하는 배치 Entity 값 hook이다.
Result<void> RowFailingCollect(Allocator&, const InstancedStruct<>&,
                               Array<LevelPlacementEntityValue>&) noexcept {
    return Result<void>::Failure(RowHookFailure);
}

constexpr LevelPlacementEntityValuesHook RowFailingHook{&RowFailingCollect};

} // namespace

// 저장(4.4절 채우기): 다른 Level payload 값에만 행이 생기고(지역 값·같은 Level 값은 없음), R이
// 상주하지 않는 World에서 다시 저장하면 이전 행을 이어 쓰며, 어느 레벨에도 없는 값은 경고 한 번과
// unresolvedEntityLevels 1이고 행이 없다. 합치기 장면은 본문 값과 payload 값이 겹쳐도 같은 entity
// 행이 하나이고 행 둘이 정렬되며 R 없이 다시 저장해도 둘 다 이어진다.
TEST(PrefabPlacement_SavePayloadEntityRows) {
    {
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
        CHECK(saved.entity[0] == entities.other && saved.level[0] == FixedId(RowOtherLevelId));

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
        CHECK(kept.entity[0] == entities.other && kept.level[0] == FixedId(RowOtherLevelId));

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

    PlacementScene scene("prefab-placement-entity-rows-merged");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    RowEntities entities;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(45));
        REQUIRE(BuildRowLevels(scene, side, entities, RowShape::Merged));
    }

    CHECK(RowsAreMergedPair(RowsOfLevel(*scene.set, LevelId), entities));

    EditorSide side(scene);
    REQUIRE(side.Start(46));
    REQUIRE(side.Open());
    {
        LogCount unresolved(RowUnresolvedNeedle);
        REQUIRE(unresolved.started);
        auto again = side.Save();
        REQUIRE(again);
        CHECK(again.Value().unresolvedEntityLevels == 0);
        CHECK(unresolved.Count() == 0);
    }

    CHECK(RowsAreMergedPair(RowsOfLevel(*scene.set, LevelId), entities));
}

// 배치 Entity 값 hook: 값과 배치 노드 꼴(placed = PrefabInstanceEntity(instanceGuid, entityFrame,
// 값))을 낸다. hook 없는 표·null 표는 타입마다 Warning과 빈 결과, 두 번 등록은 AlreadyExists,
// collect null·0 타입은 InvalidArgument, PrefabPlacement가 아닌 원소는 TypeMismatch다.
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

    const auto* hook = static_cast<const LevelPlacementEntityValuesHook*>(scene.hooks.FindExtension(
        GeneratedType<PrefabPlacement>::Id(), LevelPlacementEntityValuesExtension));
    REQUIRE(hook != nullptr && hook->collect != nullptr);
    auto untyped = RegisterLevelPlacementEntityValues(scene.hooks, TypeId{}, *hook);
    CHECK(!untyped && untyped.Error() == ErrorCode::InvalidArgument);

    InstancedStruct<> foreign;
    REQUIRE(foreign.Emplace<SoftEntityId>(scene.env.types, allocator));
    Array<LevelPlacementEntityValue> mismatched(allocator);
    auto wrong = hook->collect(allocator, foreign, mismatched);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(mismatched.IsEmpty());
}

// hook 실패: 표의 Entity 값 hook을 실패하는 hook으로 바꾸면 모으기가 Error 로그 한 번과 그 오류를
// 돌려주고, 레벨 저장이 실패하며(저장 본문은 그대로), 레벨 쿠킹이 값 모으기 Error와 함께 실패한다.
TEST(PrefabPlacement_EntityValueHookFailureStops) {
    PlacementScene scene("prefab-placement-entity-hook-failure");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    Allocator& allocator = scene.env.allocator;
    Array<uint8> before(allocator);
    AssetTypeHookRegistration failing;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(47));
        RowEntities entities;
        REQUIRE(BuildRowLevels(scene, side, entities));
        REQUIRE(scene.Body(before));

        scene.entityRegistration.Release();
        auto registered = RegisterLevelPlacementEntityValues(
            scene.hooks, GeneratedType<PrefabPlacement>::Id(), RowFailingHook);
        REQUIRE(registered);
        failing = Move(registered.Value());

        {
            LogCount failed(RowHookFailedNeedle);
            REQUIRE(failed.started);
            Array<LevelPlacementEntityValue> values(allocator);
            auto collected =
                side.world->With<Level>(side.level, [&](Level& owner) noexcept -> Result<void> {
                    return CollectLevelPlacementEntityValues(allocator, &scene.hooks,
                                                             owner.Placements(), values);
                });
            CHECK(!collected && collected.Error() == RowHookFailure);
            CHECK(failed.Count() == 1);
        }

        auto saved = side.Save();
        CHECK(!saved);
        Array<uint8> after(allocator);
        REQUIRE(scene.Body(after));
        bool same = after.Size() == before.Size();
        for (usize index = 0; same && index < after.Size(); ++index) {
            same = after[index] == before[index];
        }

        CHECK(same);
    }

    CookRig cook(allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(allocator);
    LogCount collectFailed(RowCookCollectNeedle);
    REQUIRE(collectFailed.started);
    CHECK(!CookAsset(scene, cook.level, LevelId, out));
    CHECK(collectFailed.Count() == 1);
}

// 펼치지 못한 배치(16.39.2 알려진 한계): 배치 셋을 없는 prefab으로 바꿔 쓴 L을 열면 셋 다
// 보관된다. 저장하면 B의 지역 값만 대상 레벨 모름 Warning 한 번·unresolvedEntityLevels 1이고(A의
// R Actor 값은 이전 행, C의 keeper 값은 같은 Level), 행은 (R Actor, R) 하나다.
TEST(PrefabPlacement_FailedPlacementLocalValueWarns) {
    PlacementScene scene("prefab-placement-entity-failed");
    REQUIRE(scene.ready);
    REQUIRE(PrepareRowScene(scene));
    RowEntities entities;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(48));
        REQUIRE(BuildRowLevels(scene, side, entities));
    }

    REQUIRE(RewriteRowPlacementsMissing(scene, 49));
    EditorSide side(scene);
    REQUIRE(side.Start(50));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 3);
    {
        LogCount unresolved(RowUnresolvedNeedle);
        REQUIRE(unresolved.started);
        auto saved = side.Save();
        REQUIRE(saved);
        CHECK(saved.Value().unresolvedEntityLevels == 1);
        CHECK(unresolved.Count() == 1);
    }

    const RowsView rows = RowsOfLevel(*scene.set, LevelId);
    CHECK(rows.count == 1);
    CHECK(rows.entity[0] == entities.other && rows.level[0] == FixedId(RowOtherLevelId));
}

// 쿠킹: 배치 payload 값만 R Actor를 가리키는 레벨을 쿠킹하면 경고 없이 그 행이 남아 쿠킹 패키지가
// R을 Soft로 의존한다(Cooked 본문 crossLevelEntities에는 그 값이 없다 — 행은 payload 값으로
// 남는다). 표에서 Entity 값 hook을 빼면 hook 없음 Warning 한 번이고 행이 빠져 R 의존이 없다.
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
    {
        LogCount noHook(RowNoEntityHookNeedle);
        REQUIRE(noHook.started);
        CookOutput out(scene.env.allocator);
        REQUIRE(CookAsset(scene, cook.level, LevelId, out));
        CHECK(out.warnings.IsEmpty());
        CHECK(noHook.Count() == 0);

        PackageReadOptions read;
        auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
        REQUIRE(contents);
        CHECK(RowCookDependsOn(contents.Value(), RowOtherLevelId, PackageDependencyKind::Soft));
    }

    scene.entityRegistration.Release();
    LogCount noHook(RowNoEntityHookNeedle);
    REQUIRE(noHook.started);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(noHook.Count() == 1);

    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(!RowCookDependsOn(contents.Value(), RowOtherLevelId, PackageDependencyKind::Soft));
}

} // namespace rocks::prefab_placement_entity_row_tests_file
