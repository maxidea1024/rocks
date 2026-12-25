#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/Tests/EngineAssetsTestSupport.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LevelPackageMap.h>
#include <LevelAssets/LevelLoader.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 레벨 패키지를 경로로 여는 맵의 시험이다(Docs/Design/EngineRuntime 40장 ERD230): 디스크의 쿠킹
// 패키지 → EngineAssetsSubsystem → LevelPackageMap으로 연 게임 World.
namespace rocks::level_package_map_tests_file {

using namespace level_cell_cook_test;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

namespace {

constexpr double TickSeconds = 1.0 / 60.0;
// 열지 못한 까닭마다의 로그 문구다.
constexpr const char* MissingAssetText =
    "cannot be opened as a map: the asset is not in the loaded content";
constexpr const char* NoLoaderText = "cannot be opened as a map: the world has no LevelLoader";
constexpr const char* NoManagerText = "cannot be opened as a map: the engine has no asset manager";

Result<void> RegisterMapFixtures(ModuleRegistration& modules) noexcept {
    if (auto registered = engine_assets_test::RegisterFixtureTypes(modules); !registered) {
        return registered;
    }

    return level_streaming_test::RegisterFixtureTypes(modules)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

// 디스크에 쿠킹한 레벨 하나(Main)가 있고, path의 레벨을 기본 맵으로 여는 엔진이다.
struct PackageMapScene {
    PackageMapScene(const char* name, bool withLoader) noexcept
        : source(name), cooked(source.env.allocator), disk(name), settings(DevelopmentRules()),
          subsystems{withLoader ? LevelLoader::Type() : ComponentAssetLoader::Type()} {
        if (!source.ready || PointActor<Actor>(source, Vec3d(100.0, 100.0, 0.0)).IsNull() ||
            !source.Save() || !CookMain(source, cooked, {})) {
            return;
        }

        asset_test::LoaderNode& node = disk.scene.Add(MainId);
        node.cookedPackage = cooked.sink.Bytes();
        node.cookedSidecar = cooked.sidecar.Bytes();
        ready = disk.Write() && path.TryAppend("/Game/P") && path.TryAppendFormat("{}", MainId) &&
                engine_assets_test::PrepareSettings(settings.Context(), disk.Root());
    }

    // map을 기본 맵으로 엔진을 시작한다. withAssets가 거짓이면 EngineAssets 없이 시작한다.
    Result<void> Start(const MapDesc& map, bool withAssets = true) noexcept {
        game.timeStep = {TickSeconds, 0.25, 8};
        game.worldSubsystems = subsystems;
        game.defaultMap = map;
        auto made = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        client = Move(made.Value());
        const EngineSubsystemType engineSubsystems[] = {EngineAssetsSubsystemType()};
        const Span<const EngineSubsystemType> used =
            withAssets ? Span<const EngineSubsystemType>(engineSubsystems)
                       : Span<const EngineSubsystemType>();
        EngineConfig config =
            engine_assets_test::MakeEngineConfig(&settings.Context(), used, client.Get());
        config.registerModuleTypes = &RegisterMapFixtures;
        return engine.Initialize(config);
    }

    DescriptorScene source;
    CellCook cooked;
    engine_assets_test::DiskScene disk;
    ConfigFixture settings;
    WorldSubsystemType subsystems[1];
    SystemAllocator allocator;
    StringBuilder<64> path{allocator};
    GameInstanceConfig game;
    UniquePtr<GameInstanceClient> client;
    Engine engine{allocator};
    bool ready = false;
};

} // namespace

// 경로로 연 레벨이 World의 주 Level이고 World 이름이 경로다. 옵션과 나머지 칸은 준 대로다.
TEST(LevelPackageMap_OpensCookedLevel) {
    PackageMapScene scene("level-map", true);
    REQUIRE(scene.ready);
    const MapDesc map = LevelPackageMap(scene.path.View(), "?start=North");
    CHECK(map.name == scene.path.View() && map.options == StringView("?start=North"));
    CHECK(map.kind == WorldKind::Game && map.directorType == TypeId{});
    CHECK(map.prepareContext == nullptr && map.populateContext == nullptr);

    REQUIRE(scene.Start(map));
    auto opened = scene.client->WithInstance([&scene](GameInstance& instance) noexcept {
        World* world = instance.CurrentWorld();
        if (world == nullptr || world->Name() != scene.path.View()) {
            return false;
        }

        auto asset = world->GetLevelAsset(world->MainLevel());
        return asset && asset.Value() == FixedId(MainId);
    });
    CHECK(opened && opened.Value());
    REQUIRE(scene.engine.RunFrame());
    CHECK(scene.engine.Shutdown());
}

// 콘텐츠에 없는 경로와 LevelLoader가 없는 World는 이유를 남기고 열기가 실패한다.
TEST(LevelPackageMap_Failures) {
    {
        PackageMapScene scene("level-map-missing", true);
        REQUIRE(scene.ready);
        level_streaming_test::DescriptorLogs logs(MissingAssetText);
        REQUIRE(logs.started);
        auto started = scene.Start(LevelPackageMap("/Game/Maps/NoSuchLevel"));
        CHECK(!started && started.Error() == ErrorCode::NotFound);
        logs.Pump();
        CHECK(logs.counter.errors == 1);
    }

    {
        PackageMapScene scene("level-map-no-loader", false);
        REQUIRE(scene.ready);
        level_streaming_test::DescriptorLogs logs(NoLoaderText);
        REQUIRE(logs.started);
        auto started = scene.Start(LevelPackageMap(scene.path.View()));
        CHECK(!started && started.Error() == ErrorCode::NotFound);
        logs.Pump();
        CHECK(logs.counter.errors == 1);
    }

    {
        PackageMapScene scene("level-map-no-assets", true);
        REQUIRE(scene.ready);
        level_streaming_test::DescriptorLogs logs(NoManagerText);
        REQUIRE(logs.started);
        auto started = scene.Start(LevelPackageMap(scene.path.View()), false);
        CHECK(!started && started.Error() == ErrorCode::Unsupported);
        logs.Pump();
        CHECK(logs.counter.errors == 1);
    }
}

} // namespace rocks::level_package_map_tests_file
