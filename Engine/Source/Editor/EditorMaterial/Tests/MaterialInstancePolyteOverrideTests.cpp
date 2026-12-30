#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>

// 인스턴스 창의 Polyte 대체 머티리얼 칸의 시험이다(Docs/Design/MaterialEditor 15.5절,
// Docs/Design/Polyte 12.1절): 물려받은 값 보이기, 켜고 고르고 없음으로 끊기, 끄기와 되돌리기.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

constexpr StringView PolyteToggle = "overridePolyteMaterial";
constexpr StringView PolyteMaterialAsset = "polyteMaterial.assetId";

bool StoresPolyte(MaterialInstanceBench& bench, bool isOverridden, AssetId replacement) noexcept {
    return bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        return value.overrideVirtualizedGeometry == isOverridden &&
               value.virtualizedGeometryOverride.asset == replacement;
    });
}

bool ShowsPolyte(MaterialInstanceBench& bench, bool isOverridden, AssetId replacement) noexcept {
    return bench.ShowSettings([&](MaterialInstanceObject& settings) noexcept {
        return settings.overridePolyteMaterial == isOverridden &&
               settings.polyteMaterial.assetId == replacement;
    });
}

} // namespace

TEST(MaterialInstancePolyteOverride_Edits) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    const AssetId inherited = FixedId(NextMaterialId);
    const AssetId chosen = FixedId(PostMaterialId);
    REQUIRE(bench.WithMaterial(BaseMaterialId, [&](Material& material) noexcept {
        return material.virtualizedGeometryOverride.TryAssign(inherited, StringView()).IsOk();
    }));
    REQUIRE(bench.Start());
    // 끈 칸은 부모 사슬의 값을 보이고 고칠 수 없다.
    CHECK(ShowsPolyte(bench, false, inherited));
    CHECK(!bench.SetSetting(PolyteMaterialAsset, bench.Asset(PostMaterialId)));

    // 켜면 보이던 값에서 시작한다.
    REQUIRE(bench.SetSetting(PolyteToggle, bench.Bool(true)));
    CHECK(StoresPolyte(bench, true, inherited));
    REQUIRE(bench.SetSetting(PolyteMaterialAsset, bench.Asset(PostMaterialId)));
    CHECK(StoresPolyte(bench, true, chosen));
    CHECK(ShowsPolyte(bench, true, chosen));
    CHECK(bench.UndoCount() == 2);

    // 끄면 인스턴스에서 사라지고, 다시 켜면 앞 값이다.
    REQUIRE(bench.SetSetting(PolyteToggle, bench.Bool(false)));
    CHECK(StoresPolyte(bench, false, AssetId{}));
    CHECK(ShowsPolyte(bench, false, inherited));
    REQUIRE(bench.SetSetting(PolyteToggle, bench.Bool(true)));
    CHECK(StoresPolyte(bench, true, chosen));
    REQUIRE(bench.Undo());
    CHECK(StoresPolyte(bench, false, AssetId{}));
    REQUIRE(bench.Redo());
    CHECK(StoresPolyte(bench, true, chosen));

    // 다른 종류의 에셋은 쓰지 않고 칸도 앞 값으로 돌아간다.
    (void)bench.SetSetting(PolyteMaterialAsset, bench.Asset(NewTextureId));
    CHECK(StoresPolyte(bench, true, chosen));
    CHECK(ShowsPolyte(bench, true, chosen));
    // 인스턴스도 머티리얼이다.
    REQUIRE(bench.SetSetting(PolyteMaterialAsset, bench.Asset(ParentInstanceId)));
    CHECK(StoresPolyte(bench, true, FixedId(ParentInstanceId)));
}

// 물려받은 대체 머티리얼이 지워졌어도 켜고 없음으로 끊을 수 있다. 다른 속성도 고칠 수 있다.
TEST(MaterialInstancePolyteOverride_CutsMissingAsset) {
    constexpr uint64 DeletedMaterialId = 0x504F4C5944454Cull;
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    const AssetId deleted = FixedId(DeletedMaterialId);
    REQUIRE(bench.WithMaterial(BaseMaterialId, [&](Material& material) noexcept {
        return material.virtualizedGeometryOverride.TryAssign(deleted, StringView()).IsOk();
    }));
    REQUIRE(bench.Start());
    CHECK(ShowsPolyte(bench, false, deleted));
    REQUIRE(bench.SetSetting(PolyteToggle, bench.Bool(true)));
    CHECK(StoresPolyte(bench, true, deleted));
    REQUIRE(bench.SetSetting("overridePhysicalMaterial", bench.Bool(true)));
    CHECK(StoresPolyte(bench, true, deleted));
    FieldValue none = bench.Asset(DeletedMaterialId);
    none.guid = Guid{};
    REQUIRE(bench.SetSetting(PolyteMaterialAsset, none));
    CHECK(StoresPolyte(bench, true, AssetId{}));
}

// 없음으로 덮은 인스턴스는 물려받은 값을 보이지 않는다.
TEST(MaterialInstancePolyteOverride_CutsInherited) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    const AssetId inherited = FixedId(NextMaterialId);
    REQUIRE(bench.With(ParentInstanceId, [&](MaterialInstance& value) noexcept {
        value.overrideVirtualizedGeometry = true;
        return value.virtualizedGeometryOverride.TryAssign(inherited, StringView()).IsOk();
    }));
    REQUIRE(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        value.overrideVirtualizedGeometry = true;
        return true;
    }));
    REQUIRE(bench.Start());
    CHECK(ShowsPolyte(bench, true, AssetId{}));
    REQUIRE(bench.SetSetting(PolyteToggle, bench.Bool(false)));
    CHECK(StoresPolyte(bench, false, AssetId{}));
    CHECK(ShowsPolyte(bench, false, inherited));
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
