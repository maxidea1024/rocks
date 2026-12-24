// 지형 LOD 설정·머티리얼 목록·렌더 bounds 시험이다(Docs/Design/Terrain 3.10.1절 TN4a): UE 식과
// 대조한 값, 배율·덮어쓰기·품질별 값, 강제 LOD와 자르기, 렌더러 검사를 지나는 하한, 머티리얼 순서와
// 줄지 않는 번호, Z 넓힘, 콘솔 변수 등록과 읽기.
#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/Render/TerrainLodMaterials.h>
#include <Terrain/Render/TerrainLodSettings.h>
#include <Terrain/Render/TerrainPerQualityFloat.h>
#include <Terrain/Render/TerrainRenderBounds.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_lod_settings_tests_file {

namespace {

constexpr float TerrainLodTolerance = 1e-6f;
constexpr double TerrainBoundsTolerance = 1e-9;

bool TerrainLodNear(float left, float right) noexcept {
    const float difference = left - right;
    return difference <= TerrainLodTolerance && -difference <= TerrainLodTolerance;
}

bool TerrainBoundsNear(double left, double right) noexcept {
    const double difference = left - right;
    return difference <= TerrainBoundsTolerance && -difference <= TerrainBoundsTolerance;
}

AssetId TerrainLodAsset(uint64 low) noexcept {
    AssetId id;
    id.value.high = 1;
    id.value.low = low;
    return id;
}

// LOD 하나의 덮어쓰기를 더한다.
Result<void> TerrainLodAddOverride(Array<TerrainPerLodMaterial>& out, int32 lod, AssetId material,
                                   Allocator& allocator) noexcept {
    TerrainPerLodMaterial entry(allocator);
    entry.lodIndex = lod;
    if (auto assigned = entry.material.TryAssign(material, StringView()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(entry));
}

// 번호 목록이 기대와 같은지다.
template <usize Count>
bool TerrainLodIndicesAre(const TerrainLodMaterials& materials,
                          const uint8 (&expected)[Count]) noexcept {
    if (materials.lodToMaterial.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (materials.lodToMaterial[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// UE 지형 기본값은 LOD0² 0.25, LOD1² 0.16, 분포² 9이고 63 quad subsection의 마지막 LOD는 5다.
TEST(Terrain_LodSettingsMatchUnrealDefaults) {
    const TerrainLodSettings lod = TerrainLodSettings::Compute({}, {});
    CHECK(TerrainLodNear(lod.lod0ScreenSizeSquared, 0.25f));
    CHECK(TerrainLodNear(lod.lod1ScreenSizeSquared, 0.16f));
    CHECK(TerrainLodNear(lod.lodOnePlusDistributionScalarSquared, 9.0f));
    CHECK(lod.lastLodIndex == 5 && lod.forcedLod == -1);
    // LOD 5 = 0.5 / 1.25 / 3⁴.
    const float last = 0.5f / 1.25f / 81.0f;
    CHECK(TerrainLodNear(lod.lastLodScreenSizeSquared, last * last));
    CHECK(TerrainLodNear(lod.lodBlendRange, 0.1f));

    CHECK(TerrainLodSettings::MaxLodIndex(7) == 2);
    CHECK(TerrainLodSettings::MaxLodIndex(15) == 3);
    CHECK(TerrainLodSettings::MaxLodIndex(255) == 7);
}

// 자르기와 강제 LOD: 마지막 LOD 화면 크기는 자르기 전 사슬의 그 자리 값이다.
TEST(Terrain_LodSettingsClampAndForce) {
    TerrainLodInput input;
    input.maxLodLevel = 2;
    TerrainLodSettings lod = TerrainLodSettings::Compute(input, {});
    CHECK(lod.lastLodIndex == 2 && lod.forcedLod == -1);
    const float second = 0.5f / 1.25f / 3.0f;
    CHECK(TerrainLodNear(lod.lastLodScreenSizeSquared, second * second));

    // 강제 LOD는 마지막 LOD로 잘리고 마지막 LOD가 그 값이 된다.
    input.forcedLod = 4;
    lod = TerrainLodSettings::Compute(input, {});
    CHECK(lod.lastLodIndex == 2 && lod.forcedLod == 2);
    input.forcedLod = 0;
    lod = TerrainLodSettings::Compute(input, {});
    CHECK(lod.lastLodIndex == 0 && lod.forcedLod == 0);
    CHECK(TerrainLodNear(lod.lastLodScreenSizeSquared, 0.25f));
    input.forcedLod = -7;
    CHECK(TerrainLodSettings::Compute(input, {}).forcedLod == -1);

    // 제한이 크기에서 나온 LOD보다 크면 크기가 정한다.
    input.maxLodLevel = 100;
    CHECK(TerrainLodSettings::Compute(input, {}).lastLodIndex == 5);
}

// 배율은 품질별 값을 쓰지 않는 지형에만 곱하고, 덮어쓰기는 둘 다에 마지막으로 적용된다.
TEST(Terrain_LodSettingsConsoleValues) {
    TerrainLodConsoleValues console;
    console.lod0DistributionScale = 2.0f;
    console.lodDistributionScale = 0.5f;
    TerrainLodInput input;
    TerrainLodSettings lod = TerrainLodSettings::Compute(input, console);
    CHECK(TerrainLodNear(lod.lod1ScreenSizeSquared, 0.2f * 0.2f));
    CHECK(TerrainLodNear(lod.lodOnePlusDistributionScalarSquared, 2.25f));

    input.scalable = true;
    lod = TerrainLodSettings::Compute(input, console);
    CHECK(TerrainLodNear(lod.lod1ScreenSizeSquared, 0.16f));
    CHECK(TerrainLodNear(lod.lodOnePlusDistributionScalarSquared, 9.0f));

    console.overrideLod0ScreenSize = 1.0f;
    console.overrideLod0Distribution = 4.0f;
    console.overrideLodDistribution = 2.0f;
    console.overrideLodBlendRange = 0.5f;
    const bool scalableCases[] = {false, true};
    for (const bool scalable : scalableCases) {
        input.scalable = scalable;
        lod = TerrainLodSettings::Compute(input, console);
        CHECK(TerrainLodNear(lod.lod0ScreenSizeSquared, 1.0f));
        CHECK(TerrainLodNear(lod.lod1ScreenSizeSquared, 0.0625f));
        CHECK(TerrainLodNear(lod.lodOnePlusDistributionScalarSquared, 4.0f));
        CHECK(TerrainLodNear(lod.lodBlendRange, 0.5f));
    }
}

// 잘못된 값도 렌더러 검사(LOD0² > LOD1², 분포² > 1, 섞기 범위 > 0)를 지난다.
TEST(Terrain_LodSettingsStayValid) {
    const float zero = 0.0f;
    const float infinity = 1.0f / zero;
    const float invalid[] = {0.0f, -3.0f, 0.5f, zero / zero, 1.0e30f, infinity, -infinity};
    for (const float value : invalid) {
        TerrainLodInput input;
        input.lod0ScreenSize = value;
        input.lod0Distribution = value;
        input.lodDistribution = value;
        input.lodBlendRange = value;
        const TerrainLodSettings lod = TerrainLodSettings::Compute(input, {});
        CHECK(lod.lod1ScreenSizeSquared > 0.0f);
        CHECK(lod.lod0ScreenSizeSquared > lod.lod1ScreenSizeSquared);
        CHECK(lod.lodOnePlusDistributionScalarSquared > 1.0f);
        CHECK(lod.lodBlendRange > 0.0f);
        CHECK(lod.lod0ScreenSizeSquared < infinity);
        CHECK(lod.lodOnePlusDistributionScalarSquared < infinity);
    }

    // 덮어쓰기는 필드 하한보다 작은 값도 쓴다(UE와 같다).
    TerrainLodConsoleValues console;
    console.overrideLod0ScreenSize = 0.05f;
    CHECK(TerrainLodNear(TerrainLodSettings::Compute({}, console).lod0ScreenSizeSquared, 0.0025f));
}

// proxy 입력: 품질별 값을 켜면 그 수준의 값, 아니면 보통 값이다.
TEST(Terrain_ProxyLodInput) {
    SystemAllocator allocator;
    TerrainProxy proxy(allocator);
    proxy.lod0ScreenSize = 0.7f;
    proxy.lod0DistributionSetting = 1.5f;
    proxy.lodDistributionSetting = 2.5f;
    proxy.lodBlendRange = 0.2f;
    proxy.maxLodLevel = 3;
    proxy.subsectionSizeQuads = 31;
    REQUIRE(proxy.scalableLod0ScreenSize.levels.TryPushBack(TerrainQualityValue{1, 0.9f}));
    TerrainLodInput input = proxy.LodInput(1);
    CHECK(!input.scalable && input.lod0ScreenSize == 0.7f && input.lod0Distribution == 1.5f);
    CHECK(input.lodDistribution == 2.5f && input.lodBlendRange == 0.2f);
    CHECK(input.maxLodLevel == 3 && input.subsectionSizeQuads == 31 && input.forcedLod == -1);

    proxy.useScalableLodSettings = true;
    input = proxy.LodInput(1);
    CHECK(input.scalable && input.lod0ScreenSize == 0.9f);
    CHECK(input.lod0Distribution == 1.25f && input.lodDistribution == 3.0f);
    CHECK(proxy.LodInput(2).lod0ScreenSize == 0.5f);
}

// 품질 항목이 없으면 기본값이다(이웃 수준에서 가져오지 않는다).
TEST(Terrain_PerQualityFloatFallsBackToDefault) {
    SystemAllocator allocator;
    TerrainPerQualityFloat value(allocator, 0.5f);
    REQUIRE(value.levels.TryPushBack(TerrainQualityValue{0, 0.2f}));
    REQUIRE(value.levels.TryPushBack(TerrainQualityValue{2, 0.4f}));
    CHECK(value.ValueFor(0) == 0.2f && value.ValueFor(2) == 0.4f);
    CHECK(value.ValueFor(1) == 0.5f && value.ValueFor(3) == 0.5f && value.ValueFor(-1) == 0.5f);
}

// 머티리얼 순서: component LOD → component → proxy LOD → proxy → null. null 항목은 건너뛴다.
TEST(Terrain_LodMaterialOrder) {
    SystemAllocator allocator;
    const AssetId a = TerrainLodAsset(1);
    const AssetId b = TerrainLodAsset(2);
    const AssetId c = TerrainLodAsset(3);
    const AssetId d = TerrainLodAsset(4);
    Array<TerrainPerLodMaterial> componentLods(allocator);
    Array<TerrainPerLodMaterial> proxyLods(allocator);
    REQUIRE(TerrainLodAddOverride(componentLods, 1, AssetId{}, allocator));
    REQUIRE(TerrainLodAddOverride(componentLods, 2, a, allocator));
    REQUIRE(TerrainLodAddOverride(proxyLods, 1, c, allocator));
    TerrainLodMaterialSource component{b, componentLods.View()};
    const TerrainLodMaterialSource proxy{d, proxyLods.View()};
    CHECK(TerrainLodMaterials::MaterialFor(component, proxy, 2) == a);
    CHECK(TerrainLodMaterials::MaterialFor(component, proxy, 1) == b);
    CHECK(TerrainLodMaterials::MaterialFor(component, proxy, -1) == b);
    component.material = AssetId{};
    CHECK(TerrainLodMaterials::MaterialFor(component, proxy, 1) == c);
    CHECK(TerrainLodMaterials::MaterialFor(component, proxy, 0) == d);
    CHECK(TerrainLodMaterials::MaterialFor({}, {}, 0).IsNull());
}

// 번호: LOD 0 덮어쓰기는 덮어쓰지 않은 뒤 LOD에도 쓰이고, 번호는 줄지 않는다.
TEST(Terrain_LodMaterialIndices) {
    SystemAllocator allocator;
    const AssetId a = TerrainLodAsset(1);
    const AssetId b = TerrainLodAsset(2);
    TerrainLodMaterials materials(allocator);

    // 머티리얼 없음: null 하나를 모든 LOD가 쓴다.
    REQUIRE(materials.Build({}, {}, 3));
    CHECK(materials.materials.Size() == 1 && materials.materials[0].IsNull());
    CHECK(TerrainLodIndicesAre(materials, {uint8{0}, uint8{0}, uint8{0}}));

    // A, B, A는 0, 1, 1이다.
    Array<TerrainPerLodMaterial> middle(allocator);
    REQUIRE(TerrainLodAddOverride(middle, 1, b, allocator));
    REQUIRE(materials.Build({}, {a, middle.View()}, 3));
    CHECK(materials.materials.Size() == 2);
    CHECK(materials.materials[0] == a && materials.materials[1] == b);
    CHECK(TerrainLodIndicesAre(materials, {uint8{0}, uint8{1}, uint8{1}}));

    // A, A, B, B는 0, 0, 1, 1이다(UE는 처음 나온 LOD 번호를 기억해 목록 밖 2가 나온다).
    Array<TerrainPerLodMaterial> late(allocator);
    REQUIRE(TerrainLodAddOverride(late, 2, b, allocator));
    REQUIRE(TerrainLodAddOverride(late, 3, b, allocator));
    REQUIRE(materials.Build({}, {a, late.View()}, 4));
    CHECK(TerrainLodIndicesAre(materials, {uint8{0}, uint8{0}, uint8{1}, uint8{1}}));

    // LOD 0만 덮어썼으면 뒤 LOD도 그 머티리얼이다.
    Array<TerrainPerLodMaterial> first(allocator);
    REQUIRE(TerrainLodAddOverride(first, 0, b, allocator));
    REQUIRE(materials.Build({}, {a, first.View()}, 3));
    CHECK(materials.materials.Size() == 1 && materials.materials[0] == b);
    CHECK(TerrainLodIndicesAre(materials, {uint8{0}, uint8{0}, uint8{0}}));

    CHECK(!materials.Build({}, {}, 0));
    CHECK(materials.materials.IsEmpty() && materials.lodToMaterial.IsEmpty());
}

// world 상자는 옮긴 뒤 Z를 cm만큼 넓히고, local 상자는 |scale Z|로 나눈 만큼 넓힌다.
TEST(Terrain_RenderBoundsExpandZ) {
    const Box<double> box(Vec3d(0.0, 0.0, -10.0), Vec3d(63.0, 63.0, 30.0));
    const Transform placed(Quatd::Identity(), Vec3d(1000.0, 0.0, 500.0), Vec3d(100.0, 100.0, 2.0));
    const TerrainRenderBounds bounds = TerrainRenderBounds::Compute(box, placed, 25.0, 50.0);
    CHECK(TerrainBoundsNear(bounds.world.origin.x, 1000.0 + 3150.0));
    CHECK(TerrainBoundsNear(bounds.world.boxExtent.x, 3150.0));
    CHECK(TerrainBoundsNear(bounds.world.origin.z - bounds.world.boxExtent.z, 480.0 - 25.0));
    CHECK(TerrainBoundsNear(bounds.world.origin.z + bounds.world.boxExtent.z, 560.0 + 50.0));
    CHECK(TerrainBoundsNear(bounds.world.sphereRadius, bounds.world.boxExtent.Length()));
    CHECK(TerrainBoundsNear(bounds.local.origin.z - bounds.local.boxExtent.z, -10.0 - 12.5));
    CHECK(TerrainBoundsNear(bounds.local.origin.z + bounds.local.boxExtent.z, 30.0 + 25.0));

    // scale Z가 음수면 local의 위·아래가 바뀐다.
    Transform flipped = placed;
    flipped.scale.z = -2.0;
    const TerrainRenderBounds mirrored = TerrainRenderBounds::Compute(box, flipped, 25.0, 50.0);
    CHECK(TerrainBoundsNear(mirrored.world.origin.z - mirrored.world.boxExtent.z, 440.0 - 25.0));
    CHECK(TerrainBoundsNear(mirrored.local.origin.z - mirrored.local.boxExtent.z, -10.0 - 25.0));
    CHECK(TerrainBoundsNear(mirrored.local.origin.z + mirrored.local.boxExtent.z, 30.0 + 12.5));

    // scale 0과 상자를 뒤집는 음수 넓힘도 뒤집히지 않은 상자다.
    Transform flat = placed;
    flat.scale.z = 0.0;
    CHECK(TerrainBoundsNear(TerrainRenderBounds::Compute(box, flat, 25.0, 50.0).local.boxExtent.z,
                            20.0));
    const TerrainRenderBounds shrunk = TerrainRenderBounds::Compute(box, placed, -500.0, -500.0);
    CHECK(shrunk.world.boxExtent.z == 0.0 && shrunk.local.boxExtent.z == 0.0);
}

// 콘솔 변수는 기본값이 계산 기본값과 같고, 넣은 값과 품질 수준이 읽힌다. 범위 밖은 거부한다.
TEST(Terrain_LodConsoleSettings) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(terrain::RegisterTerrainConsoleSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(TerrainLodConsoleValues::Current() == TerrainLodConsoleValues{});
#if ROCKS_WITH_EDITOR_DATA
        CHECK(terrain::ConsoleViewMode() == TerrainViewMode::Normal);
#endif
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(terrain::RegisterTerrainConsoleSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "terrain.lod_distribution_scale", "0.5"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "quality.terrain", "1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "terrain.lod0_distribution_scale", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const TerrainLodConsoleValues values = TerrainLodConsoleValues::Current();
    CHECK(values.lodDistributionScale == 0.5f && values.quality == 1);
    CHECK(values.lod0DistributionScale == 1.0f);
}

} // namespace rocks::test::terrain_lod_settings_tests_file
