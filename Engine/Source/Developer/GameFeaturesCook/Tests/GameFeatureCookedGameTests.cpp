#include "../../../Runtime/GameFeatures/Tests/GameFeatureGameScene.h"
#include "../../../Runtime/ModularGameplay/Tests/ActorExtensionTestSupport.h"
#include "../../AssetCooker/Tests/CookProjectTestSupport.h"

#include <AssetDatabase/AssetBundleTags.h>
#include <AssetDatabase/PluginMountDesc.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureActionAddComponents.generated.h>
#include <GameFeatures/GameFeatureActionAddComponents.h>
#include <GameFeaturesCook/GameFeatureDataCook.h>
#include <TestSupport/Test.h>

// 게임 기능의 처음부터 끝까지다(Docs/Design/ModularGameplay 6.9절): 에디터가 저장하는 모양의
// 플러그인 콘텐츠를 진짜 쿠킹으로 굽고, 그 결과를 읽는 게임에서 켜고 끈다.
namespace rocks::game_feature_test::cooked_game_tests_file {

using namespace rocks::cook_project_test;
using test::actor_extension::HeroActor;
using test::actor_extension::Part;
using State = GameFeatureState;

namespace {

constexpr uint64 FeatureId = 2900;
constexpr uint64 LureId = 2901;
constexpr uint64 UnusedId = 2902;
constexpr StringView CookedPrefix = "Saved/Cooked/Windows/";

// 플러그인 Fishing을 가진 프로젝트다. 기능의 action 둘은 컴포넌트를 붙이고, 클라이언트에서 Lure를
// 읽는다. Unused는 아무도 쓰지 않는 플러그인 에셋이다.
struct FishingProject : ProjectScene {
    explicit FishingProject(AssetEnv& sceneEnv) noexcept
        : ProjectScene(sceneEnv, "game-feature-cook") {
        settings.alwaysCook.Clear();
    }

    bool Author() noexcept {
        const ObjectHandle lure = MakeAsset<TestAsset>(*env.source, LureId, lurePackage);
        const ObjectHandle unused = MakeAsset<TestAsset>(*env.source, UnusedId, unusedPackage);
        const ObjectHandle data = MakeAsset<GameFeatureData>(*env.source, FeatureId, dataPackage);
        auto directory = TryFormat(env.allocator, "{}/Plugins/Fishing", layout.Root());
        if (lure.IsNull() || unused.IsNull() || data.IsNull() || !directory || !AddActions(data)) {
            return false;
        }

        const PluginMountDesc plugin{
            .name = "Fishing", .directory = directory.Value().View(), .gameFeature = true};
        for (const StringView folder : {StringView("Plugins"), StringView("Plugins/Fishing"),
                                        StringView("Plugins/Fishing/Content")}) {
            if (!files.AddDirectory(folder)) {
                return false;
            }
        }

        return layout.SetPlugins(Span<const PluginMountDesc>(&plugin, 1)) &&
               Save("Plugins/Fishing/Content/Fishing.rasset", dataPackage.Handle()) &&
               Save("Plugins/Fishing/Content/Lure.rasset", lurePackage.Handle()) &&
               Save("Plugins/Fishing/Content/Unused.rasset", unusedPackage.Handle()) &&
               index.Rebuild(files, ReadOptions());
    }

    bool AddActions(ObjectHandle data) noexcept {
        using Preload = game_feature_fixture::TestFeatureAction;
        using Components = GameFeatureActionAddComponents;
        ObjectRegistry& registry = *env.source;
        const ObjectHandle preload =
            asset_test::Make<Preload>(registry, TypeIdOf<Preload>(), data, "Preload");
        const ObjectHandle components =
            asset_test::Make<Components>(registry, TypeIdOf<Components>(), data, "Components");
        GameFeatureComponentEntry entry;
        entry.actorClass = ClassRef<Actor>(ObjectTypeIdOf<HeroActor>());
        entry.componentClass = ClassRef<Component>(ObjectTypeIdOf<Part>());
        return !preload.IsNull() && !components.IsNull() &&
               WithBorrow<Preload>(registry, preload,
                                   [](Preload& value) noexcept {
                                       return value.label.TryAssign("p") &&
                                              value.clientAsset.TryAssign(FixedId(LureId), "");
                                   }) &&
               WithBorrow<Components>(registry, components,
                                      [&entry](Components& value) noexcept {
                                          return value.components.TryPushBack(entry).IsOk();
                                      }) &&
               WithBorrow<GameFeatureData>(registry, data, [&](GameFeatureData& value) noexcept {
                   for (const ObjectHandle action : {preload, components}) {
                       if (!registry.InsertReferenceAt(registry.OwnerAccess(), data, value.actions,
                                                       value.actions.Size(), action)) {
                           return false;
                       }
                   }

                   return true;
               });
    }

    // 에디터처럼 bundle 태그와 함께 저장한다.
    bool Save(StringView file, ObjectHandle package) noexcept {
        ObjectRegistry& registry = *env.source;
        AssetTagSink sink(env.allocator);
        if (!CollectPackageBundleTags(registry, registry.OwnerAccess(), package, env.allocator,
                                      sink)) {
            return false;
        }

        auto tags = sink.Write(env.allocator);
        if (!tags) {
            return false;
        }

        PackageWriteOptions options = EditorOptions();
        options.tags = tags.Value().View();
        const Array<uint8> bytes = Write(env.allocator, registry, package, options);
        return !bytes.IsEmpty() && files.AddFile(file, bytes.View());
    }

    // 쿠킹한 파일을 게임이 읽을 폴더(서명한 매니페스트)에 옮긴다.
    bool Deliver(engine_assets_test::DiskScene& disk) noexcept {
        if (!disk.WriteManifestBytes(files.Bytes(Manifest))) {
            return false;
        }

        uint32 delivered = 0;
        for (usize node = 0; node < files.NodeCount(); ++node) {
            const StringView name = files.NodeName(node);
            if (!name.StartsWith(CookedPrefix, StringComparison::CaseSensitive) ||
                name == Manifest || files.Bytes(name).IsEmpty()) {
                continue;
            }

            StringBuilder<> path(env.allocator);
            const StringView inner = name.SliceBytes(CookedPrefix.ByteCount(),
                                                     name.ByteCount() - CookedPrefix.ByteCount());
            if (!path.TryAppendFormat("{}/{}", disk.Root(), inner) ||
                !asset_test::MakeParent(path.View()) ||
                !asset_test::WriteWholeFile(path.View(), files.Bytes(name))) {
                return false;
            }

            ++delivered;
        }

        return delivered != 0;
    }

    RootRef<Package> dataPackage;
    RootRef<Package> lurePackage;
    RootRef<Package> unusedPackage;
};

} // namespace

TEST(GameFeatureCookedGame_TurnsOnAndOff) {
    FeatureGame game("cookedgame");
    REQUIRE(game.Add("Fishing", "", "", "Active") != nullptr);
    FishingProject project(game.disk.env);
    REQUIRE(project.ready && project.Author());
    GameFeatureDataCookProcessor processor;
    REQUIRE(RegisterGameFeatureDataCookProcessor(&processor, project.processors));
    CookProjectResult result(project.env.allocator);
    REQUIRE(CookProject(project.env.allocator, project.Request(), result));
    // 설정에 아무것도 적지 않아도 기능의 데이터와 그 bundle이 든다. 쓰지 않는 에셋은 빠진다.
    REQUIRE(result.published && result.diagnostics.IsEmpty());
    CHECK(result.targets == 2 && result.cooked == 2);
    REQUIRE(project.Deliver(game.disk));

    uint32 heroes = 0;
    game.Populate([&heroes](World& world) noexcept {
        const auto hero = world.SpawnActor(ObjectTypeIdOf<HeroActor>());
        CHECK(hero && test::actor_extension::CountComponents(world, hero.Value(),
                                                             ObjectTypeIdOf<Part>()) == 1);
        ++heroes;
    });
    REQUIRE(game.Start({.warm = false, .play = true, .cookedRoot = game.disk.Root()}));
    CHECK(heroes == 1 && game.IsAt("Fishing", State::Active));
    CHECK(game.IsAssetLoaded(LureId) && game.IsAssetLoaded(FeatureId));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(!hero.IsNull() && game.Count<Part>(hero) == 1);
    CHECK(game.log.Text().Contains("Fishing.p+on") && game.log.Text().Contains("Fishing=Active"));

    REQUIRE(game.Reach("Fishing", State::Loaded));
    CHECK(game.Count<Part>(hero) == 0 && game.IsAssetLoaded(LureId));
    REQUIRE(game.Reach("Fishing", State::Installed));
    // 놓은 다음 프레임의 Pump가 내린다.
    REQUIRE(game.Frame(2));
    CHECK(!game.IsAssetLoaded(LureId) && !game.IsAssetLoaded(FeatureId));
}

} // namespace rocks::game_feature_test::cooked_game_tests_file
