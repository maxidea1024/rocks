#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <PrefabEditor/PrefabPlacementSoftValues.h>
#include <World/Level.generated.h>
#include "PrefabLayeredTestScene.h"

// 배치·중첩 override payload 안 Soft 값의 저장 의존 시험이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.4절 PF7g2): 고아로 carry된 override 값이 다른 에셋을 Soft로
// 가리키면 레벨 저장·prefab 저장 의존 표에 그 에셋이 Hard로 들어간다. 배치 원소 타입의 hook이
// 없으면 타입마다 Warning이고 값은 빠진다.
namespace rocks::prefab_placement_test::placement_soft_values_file {

namespace {

using namespace save_test;
using layered_test::LogCount;

// hook 없음 경고 문구다(LevelAssetsEditor CollectLevelPlacementSoftValues).
constexpr const char* NoSoftHookNeedle = "have no soft value hook";

// BaseId를 Soft로 가리키는 고아 값 항목 하나로 PrefabId 원형을 놓는다(적용은 고아로 둔다).
Result<PrefabInstanceId> PlaceSoftOrphan(SaveScene& save, Guid instance) noexcept {
    PrefabOverrideSet set(save.scene.env.allocator);
    if (!MakeSoftOrphanSet(FixedId(BaseId), set)) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::InvalidArgument);
    }

    return save.Place(instance, PrefabId, At(FirstX, 0.0, 0.0), &set);
}

// 편집 레벨의 배치 원소 Soft 값을 table로 모은다.
Result<void> CollectPlaced(SaveScene& save, const AssetTypeHookTable* table,
                           Array<SoftObjectRef<>>& out) noexcept {
    return save.side.world->With<Level>(
        save.side.level, [&](Level& owner) noexcept -> Result<void> {
            return CollectLevelPlacementSoftValues(save.scene.env.allocator, table,
                                                   owner.Placements(), out);
        });
}

} // namespace

// 레벨 저장(N4): 배치 override payload의 Soft 대상이 레벨 의존 표에 Hard로 들어간다(본문 인코딩만
// 보면 빠진다). 적용은 그 값 항목을 고아로 두고 추적 기록이 저장 sync에 다시 낸다.
TEST(PrefabSoftValues_LevelSaveListsPlacementSoftTarget) {
    SaveScene save("prefab-soft-level-save");
    REQUIRE(save.ready);
    REQUIRE(save.side.Save());
    CHECK(save.DependencyOf(LevelId, BaseId) == static_cast<PackageDependencyKind>(0));

    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    CHECK(record->unapplied.Size() == 1);
    REQUIRE(save.side.Save());
    CHECK(save.DependencyOf(LevelId, PrefabId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(LevelId, BaseId) == PackageDependencyKind::Hard);
}

// prefab 저장(N5): 중첩 배치 override payload의 Soft 대상이 prefab 의존 표에 Hard로 들어간다.
TEST(PrefabSoftValues_PrefabSaveListsNestedOverrideSoftTarget) {
    SaveScene save("prefab-soft-prefab-save");
    REQUIRE(save.ready);
    auto placed = PlaceSoftOrphan(save, FirstInstance);
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    auto saved = save.Save(save.Input(ids));
    REQUIRE(saved);
    CHECK(saved.Value().nested == 1);
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(asset->nested[0].overrides.values.Size() == 1);
    CHECK(save.DependencyOf(OuterId, PrefabId) == PackageDependencyKind::Hard);
    CHECK(save.DependencyOf(OuterId, BaseId) == PackageDependencyKind::Hard);
}

// 배치 원소 hook 표(N3): 등록한 표는 PrefabPlacement payload의 Soft 값을 내고, 등록이 없는 표·표
// 없음은 타입마다 Warning 하나 뒤 값을 내지 않는다(빈 원소는 건너뛴다).
TEST(PrefabSoftValues_PlacementHookTableCollectsOrWarns) {
    SaveScene save("prefab-soft-hook-table");
    REQUIRE(save.ready);
    REQUIRE(PlaceSoftOrphan(save, FirstInstance));
    REQUIRE(PlaceSoftOrphan(save, SecondInstance));
    REQUIRE(save.side.Save());
    Allocator& allocator = save.scene.env.allocator;

    Array<SoftObjectRef<>> values(allocator);
    REQUIRE(CollectPlaced(save, &save.scene.hooks, values));
    REQUIRE(values.Size() == 2);
    for (const SoftObjectRef<>& value : values) {
        CHECK(value.asset == FixedId(BaseId));
        CHECK(value.objectPath.ByteCount() == 0);
    }

    {
        LogCount warnings(NoSoftHookNeedle);
        REQUIRE(warnings.started);
        AssetTypeHookTable empty(allocator, save.scene.env.types);
        Array<SoftObjectRef<>> none(allocator);
        REQUIRE(CollectPlaced(save, &empty, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 1);
        REQUIRE(CollectPlaced(save, nullptr, none));
        CHECK(none.IsEmpty());
        CHECK(warnings.Count() == 2);
    }

    // 같은 타입 두 번 등록은 AlreadyExists, collect null은 InvalidArgument다.
    auto again = RegisterPrefabPlacementSoftValues(save.scene.hooks);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    const LevelPlacementSoftValuesHook empty{};
    auto invalid = RegisterLevelPlacementSoftValues(save.scene.hooks,
                                                    GeneratedType<PrefabPlacement>::Id(), empty);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::prefab_placement_test::placement_soft_values_file
