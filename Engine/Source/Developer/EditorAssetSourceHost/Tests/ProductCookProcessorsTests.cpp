// 제품 쿠킹 처리기 등록 시험이다(Docs/Design/Terrain 9.7.5절 TN12a4, Docs/Design/EngineRuntime
// 46.6절): 등록은 레벨 처리기에 지형 component, 지형 충돌, 휘는 메시의 행 쿠커를 걸고, 두 번째
// 등록과 설정 없는 등록은 거부한다.
#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/TextLibraryData.generated.h>
#include <HostConfig/HostSettings.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/TypeRegistry.h>
#include <Physics/PhysicsSettings.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>

namespace rocks::test::product_cook_processors_tests_file {

TEST(ProductCookProcessors_RegistersLevelComponentCookers) {
    SystemAllocator system;
    HostSettings settings(system);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.CompleteStartup());
    TypeRegistry types(system);
    {
        ProductCookProcessors processors(system, nullptr);
        processors.settings = &settings.Context();
        DefaultCookProcessor fallback;
        CookProcessorTable table(system, types, fallback);
        REQUIRE(RegisterProductCookProcessors(&processors, table));
        CHECK(!RegisterProductCookProcessors(&processors, table));

        auto level = table.Find(GeneratedType<LevelAsset>::Id());
        REQUIRE(level);
        CHECK(level.Value() == &processors.level);
        auto grassType = table.Find(GeneratedType<TerrainGrassType>::Id());
        REQUIRE(grassType);
        CHECK(grassType.Value() == &processors.terrainGrassType);
        auto renderTarget = table.Find(GeneratedType<RenderTargetTexture>::Id());
        REQUIRE(renderTarget);
        CHECK(renderTarget.Value() == &processors.renderTargetTexture);
        auto fontFace = table.Find(GeneratedType<FontFace>::Id());
        auto font = table.Find(GeneratedType<Font>::Id());
        REQUIRE(fontFace && font);
        CHECK(fontFace.Value() == &processors.fontFace && font.Value() == &processors.font);
        // 빠지면 기본 처리기가 서버 패키지에도 ICU 자료를 넣는다.
        auto textLibraryData = table.Find(GeneratedType<TextLibraryData>::Id());
        REQUIRE(textLibraryData);
        CHECK(textLibraryData.Value() == &processors.textLibraryData);
        // 이미 걸린 타입은 다시 걸 수 없다.
        const TerrainComponentDataCooker components;
        const TerrainCollisionDataCooker collision;
        auto componentAgain = processors.level.AddComponentDataCooker(
            GeneratedType<TerrainComponent>::Id(), components);
        CHECK(!componentAgain && componentAgain.Error() == ErrorCode::AlreadyExists);
        auto collisionAgain = processors.level.AddComponentDataCooker(
            GeneratedType<TerrainCollisionComponent>::Id(), collision);
        CHECK(!collisionAgain && collisionAgain.Error() == ErrorCode::AlreadyExists);
        const SplineMeshCollisionCooker spline(system);
        auto splineAgain = processors.level.AddComponentDataCooker(
            GeneratedType<SplineMeshComponent>::Id(), spline);
        CHECK(!splineAgain && splineAgain.Error() == ErrorCode::AlreadyExists);
    }

    {
        ProductCookProcessors unset(system, nullptr);
        DefaultCookProcessor fallback;
        CookProcessorTable table(system, types, fallback);
        auto refused = RegisterProductCookProcessors(&unset, table);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(types.Shutdown());
}

} // namespace rocks::test::product_cook_processors_tests_file
