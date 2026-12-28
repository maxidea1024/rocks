// 지형 조합 머티리얼 고르기 시험이다(Docs/Design/Terrain 14.7.1절): UE 결과 표의 줄마다의 원본과
// 마커, LOD 덮어쓰기와 구멍, 이름과 배치 순서, null 원본, 잘못된 값, 할당 실패. Polyte 메시의
// 조합(16.5절)도 같은 원본으로 본다.
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Fatal.h>
#include <Terrain/Polyte/TerrainPolyteCombination.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_combinations_tests_file {

namespace {

constexpr int32 PickQuads = 63;
constexpr usize PickLodCount = 6;
constexpr uint64 MaxPickAttempts = 64;

AssetId PickAsset(uint64 low) noexcept {
    AssetId id;
    id.value.high = 0x5049434b;
    id.value.low = low;
    return id;
}

const AssetId PickGround = PickAsset(1);
const AssetId PickFar = PickAsset(2);
const AssetId PickHole = PickAsset(3);
const AssetId PickOwn = PickAsset(4);
const AssetId PickGrass = PickAsset(10);
const AssetId PickRock = PickAsset(11);

// 이름 pool과 배치 목록이다. 원본은 시험이 source에 넣는다.
struct PickScene {
    PickScene() noexcept : names(allocator), allocations(allocator), perLod(allocator) {
        if (!names.Initialize()) {
            platform::Fatal("Terrain combination test names could not be initialized");
        }

        source.proxy.material = PickGround;
    }

    ~PickScene() noexcept {
        CHECK(names.Shutdown());
    }

    // 빈 name은 이름 없는 배치다.
    void Paint(AssetId layer, StringView name, int32 texture) noexcept {
        TerrainWeightmapAllocation allocation(allocator);
        allocation.textureIndex = texture;
        auto interned = names.TryIntern(name);
        if (!interned || !allocation.layerInfo.TryAssign(layer, StringView())) {
            platform::Fatal("Terrain combination test allocation could not be made");
        }

        allocation.layerName = interned.Value();
        if (!allocations.TryPushBack(Move(allocation))) {
            platform::Fatal("Terrain combination test allocation could not be added");
        }

        source.allocations = allocations.View();
    }

    void OverrideLod(int32 lod, AssetId material) noexcept {
        TerrainPerLodMaterial entry(allocator);
        entry.lodIndex = lod;
        if (!entry.material.TryAssign(material, StringView()) || !perLod.TryPushBack(Move(entry))) {
            platform::Fatal("Terrain combination test override could not be added");
        }

        source.proxy.perLod = perLod.View();
    }

    // 원본이 material 하나이고 값이 layers인가다.
    bool Picks(AssetId material, StringView layers) noexcept {
        TerrainCombinations combinations(allocator);
        if (!combinations.Build(source, PickQuads, names) || combinations.Count() != 1 ||
            !combinations.HasRecipe(0) ||
            combinations.sources.lodToMaterial.Size() != PickLodCount) {
            return false;
        }

        const DerivedAssetRecipeView recipe = combinations.Recipe(0);
        return recipe.generator == TerrainMaterialGeneratorName && recipe.source == material &&
               recipe.value == layers && DerivedAssetId(recipe).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    Array<TerrainWeightmapAllocation> allocations;
    Array<TerrainPerLodMaterial> perLod;
    TerrainCombinationSource source;
};

} // namespace

// UE 결과 표(14.7.1절)에서 머티리얼을 열지 않고 정하는 줄들이다.
TEST(TerrainCombinations_PicksSourceAndMarker) {
    PickScene scene;
    CHECK(scene.Picks(PickGround, ""));
    scene.Paint(PickRock, "Rock", 0);
    scene.Paint(PickGrass, "Grass", 1);
    // 구멍을 칠하지 않으면 구멍 머티리얼을 쓰지 않는다.
    scene.source.proxyHoleMaterial = PickHole;
    CHECK(scene.Picks(PickGround, "1:grass,0:rock"));
    CHECK(!scene.source.HasHoles());

    scene.Paint(EngineTerrainHoleLayerId, "Hole", 0);
    CHECK(scene.source.HasHoles());
    CHECK(scene.Picks(PickHole, "1:grass,0:hole,0:rock"));
    // component 값이 proxy 값보다 먼저다.
    scene.source.componentHoleMaterial = PickOwn;
    CHECK(scene.Picks(PickOwn, "1:grass,0:hole,0:rock"));
    // 구멍 머티리얼이 없으면 원본에 마커를 단다.
    scene.source.componentHoleMaterial = AssetId{};
    scene.source.proxyHoleMaterial = AssetId{};
    CHECK(scene.Picks(PickGround, "holes,1:grass,0:hole,0:rock"));
    // component 머티리얼은 proxy 머티리얼보다 먼저다.
    scene.source.component.material = PickOwn;
    CHECK(scene.Picks(PickOwn, "holes,1:grass,0:hole,0:rock"));
}

// grass는 LOD 0에 그리는 소스 머티리얼이 정한다. 구멍을 칠했고 구멍 머티리얼이 있으면 그것이다.
TEST(TerrainCombinations_GrassFollowsLodZero) {
    PickScene scene;
    CHECK(scene.source.SurfaceMaterial() == PickGround);
    scene.OverrideLod(2, PickFar);
    CHECK(scene.source.SurfaceMaterial() == PickGround);
    scene.OverrideLod(0, PickOwn);
    CHECK(scene.source.SurfaceMaterial() == PickOwn);

    scene.source.proxyHoleMaterial = PickHole;
    CHECK(scene.source.HoleMaterial().IsNull());
    CHECK(scene.source.SurfaceMaterial() == PickOwn);
    scene.Paint(EngineTerrainHoleLayerId, "Hole", 0);
    CHECK(scene.source.HoleMaterial() == PickHole);
    CHECK(scene.source.SurfaceMaterial() == PickHole);

    PickScene none;
    none.source.proxy.material = AssetId{};
    CHECK(none.source.SurfaceMaterial().IsNull());
}

// LOD마다 원본이 다르면 조합도 여럿이고 값은 하나를 함께 쓴다. 구멍 머티리얼은 모든 LOD를 덮는다.
TEST(TerrainCombinations_LodOverrides) {
    PickScene scene;
    scene.Paint(PickGrass, "Grass", 0);
    scene.OverrideLod(2, PickFar);
    TerrainCombinations combinations(scene.allocator);
    REQUIRE(combinations.Build(scene.source, PickQuads, scene.names));
    REQUIRE(combinations.Count() == 2);
    CHECK(combinations.Recipe(0).source == PickGround && combinations.Recipe(1).source == PickFar);
    CHECK(combinations.Recipe(0).value == "0:grass" && combinations.Recipe(1).value == "0:grass");
    const uint8 lods[PickLodCount] = {0, 0, 1, 1, 1, 1};
    REQUIRE(combinations.sources.lodToMaterial.Size() == PickLodCount);
    for (usize lod = 0; lod < PickLodCount; ++lod) {
        CHECK(combinations.sources.lodToMaterial[lod] == lods[lod]);
    }

    scene.Paint(EngineTerrainHoleLayerId, "Hole", 0);
    REQUIRE(combinations.Build(scene.source, PickQuads, scene.names));
    REQUIRE(combinations.Count() == 2);
    CHECK(combinations.Recipe(1).source == PickFar &&
          combinations.Recipe(1).value == "holes,0:grass,0:hole");
    scene.source.proxyHoleMaterial = PickHole;
    CHECK(scene.Picks(PickHole, "0:grass,0:hole"));
}

// 배치 순서와 이름의 대소문자는 레시피를 바꾸지 않고, 되돌린 배치는 같은 id로 돌아온다. 이름이 빈
// 배치는 뺀다.
TEST(TerrainCombinations_SameFieldsSameRecipe) {
    PickScene left;
    left.Paint(PickGrass, "Grass", 0);
    left.Paint(PickRock, "Rock", 1);
    PickScene right;
    right.Paint(PickRock, "ROCK", 1);
    right.Paint(PickOwn, "", 0);
    right.Paint(PickGrass, "grass", 0);
    TerrainCombinations first(left.allocator);
    TerrainCombinations second(right.allocator);
    REQUIRE(first.Build(left.source, PickQuads, left.names));
    REQUIRE(second.Build(right.source, PickQuads, right.names));
    REQUIRE(first.Count() == 1 && second.Count() == 1);
    const AssetId id = DerivedAssetId(first.Recipe(0)).Value();
    CHECK(id == DerivedAssetId(second.Recipe(0)).Value());

    left.allocations[1].textureIndex = 0;
    REQUIRE(first.Build(left.source, PickQuads, left.names));
    CHECK(DerivedAssetId(first.Recipe(0)).Value() != id);
    left.allocations[1].textureIndex = 1;
    REQUIRE(first.Build(left.source, PickQuads, left.names));
    CHECK(DerivedAssetId(first.Recipe(0)).Value() == id);
}

TEST(TerrainCombinations_NullSourceAndBadValues) {
    PickScene scene;
    scene.Paint(PickGrass, "Grass", 0);
    scene.source.proxy.material = AssetId{};
    TerrainCombinations combinations(scene.allocator);
    REQUIRE(combinations.Build(scene.source, PickQuads, scene.names));
    REQUIRE(combinations.Count() == 1);
    CHECK(!combinations.HasRecipe(0));

    // 원본이 없는 LOD와 있는 LOD가 함께 있을 수 있다.
    scene.OverrideLod(1, PickFar);
    REQUIRE(combinations.Build(scene.source, PickQuads, scene.names));
    REQUIRE(combinations.Count() == 2);
    CHECK(!combinations.HasRecipe(0) && combinations.HasRecipe(1));

    const auto rejected = [&](int32 quads) noexcept {
        const Result<void> built = combinations.Build(scene.source, quads, scene.names);
        return !built && built.Error() == ErrorCode::InvalidArgument && combinations.Count() == 0 &&
               combinations.sources.lodToMaterial.IsEmpty() && combinations.layers.IsEmpty() &&
               !combinations.masksHoles;
    };
    // 앞 결과의 구멍 마커도 남지 않는다.
    combinations.masksHoles = true;
    CHECK(rejected(0));
    combinations.masksHoles = true;
    CHECK(rejected(PickQuads + 1));
    scene.allocations[0].textureIndex = -1;
    CHECK(rejected(PickQuads));
}

TEST(TerrainCombinations_AllocationFailures) {
    PickScene scene;
    scene.Paint(PickGrass, "A layer name that does not fit in any inline text buffer", 0);
    scene.Paint(PickRock, "Another layer name that does not fit in any inline text buffer", 1);
    test::NFailAllocator failing(scene.allocator);
    bool built = false;
    for (uint64 attempt = 1; attempt < MaxPickAttempts && !built; ++attempt) {
        TerrainCombinations combinations(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> result = combinations.Build(scene.source, PickQuads, scene.names);
        failing.DisableFailure();
        built = result.IsOk();
        CHECK(built || (result.Error() == ErrorCode::OutOfMemory && combinations.Count() == 0 &&
                        combinations.layers.IsEmpty()));
    }

    CHECK(built);
}

// Polyte의 조합은 LOD 0의 머티리얼 하나다. 구멍 layer는 레시피에서 빠지고 다른 layer의 번호는
// 그대로다.
TEST(TerrainPolyteCombination_PicksLodZeroWithoutHoles) {
    PickScene scene;
    TerrainPolyteCombination combination(scene.allocator);
    const auto picks = [&](AssetId material, StringView layers) noexcept {
        if (!combination.Build(scene.source, scene.names) || !combination.HasRecipe()) {
            return false;
        }

        const DerivedAssetRecipeView recipe = combination.Recipe();
        return recipe.generator == TerrainMaterialGeneratorName && recipe.source == material &&
               recipe.value == layers && DerivedAssetId(recipe).IsOk();
    };
    CHECK(picks(PickGround, "polyte"));
    scene.Paint(PickRock, "Rock", 0);
    scene.Paint(PickOwn, "", 0);
    scene.Paint(PickGrass, "Grass", 1);
    scene.OverrideLod(2, PickFar);
    CHECK(picks(PickGround, "polyte,1:grass,0:rock"));
    scene.Paint(EngineTerrainHoleLayerId, "Hole", 0);
    CHECK(picks(PickGround, "polyte,1:grass,0:rock"));
    // 구멍을 칠한 component는 heightmap과 같이 구멍 머티리얼이 먼저다.
    scene.source.proxyHoleMaterial = PickHole;
    CHECK(picks(PickHole, "polyte,1:grass,0:rock"));
    scene.source.proxyHoleMaterial = AssetId{};
    scene.OverrideLod(0, PickOwn);
    CHECK(picks(PickOwn, "polyte,1:grass,0:rock"));

    // 같은 칠의 heightmap 조합과 다른 에셋이다.
    TerrainCombinations heightmap(scene.allocator);
    REQUIRE(heightmap.Build(scene.source, PickQuads, scene.names));
    CHECK(DerivedAssetId(heightmap.Recipe(0)).Value() !=
          DerivedAssetId(combination.Recipe()).Value());

    scene.source.proxy.perLod = {};
    scene.source.proxy.material = AssetId{};
    REQUIRE(combination.Build(scene.source, scene.names));
    CHECK(!combination.HasRecipe());
}

TEST(TerrainPolyteCombination_FailuresLeaveItEmpty) {
    PickScene scene;
    scene.Paint(PickGrass, "A layer name that does not fit in any inline text buffer", 0);
    scene.Paint(PickRock, "Another layer name that does not fit in any inline text buffer", 1);
    test::NFailAllocator failing(scene.allocator);
    bool built = false;
    for (uint64 attempt = 1; attempt < MaxPickAttempts && !built; ++attempt) {
        TerrainPolyteCombination combination(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> result = combination.Build(scene.source, scene.names);
        failing.DisableFailure();
        built = result.IsOk();
        CHECK(built || (result.Error() == ErrorCode::OutOfMemory && !combination.HasRecipe() &&
                        combination.layers.IsEmpty()));
    }

    CHECK(built);
    TerrainPolyteCombination combination(scene.allocator);
    REQUIRE(combination.Build(scene.source, scene.names));
    scene.allocations[1].textureIndex = -1;
    CHECK(combination.Build(scene.source, scene.names).Error() == ErrorCode::InvalidArgument);
    CHECK(!combination.HasRecipe() && combination.layers.IsEmpty());
}

} // namespace rocks::test::terrain_combinations_tests_file
