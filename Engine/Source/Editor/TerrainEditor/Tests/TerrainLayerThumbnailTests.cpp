// Target Layers 줄의 썸네일이 패널에서 도는 시험이다(Docs/Design/Terrain 8.10.5절 TND41 — 에디터
// 데이터 빌드): 켜지는 조건, 머티리얼과 프로젝트 설정과 보기 모드를 따르기, 오류를 한 번 알리기,
// 누르기, 모드가 끝날 때 놓기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorFramework/Tests/AssetThumbnailTestSupport.h"

#include <AssetRuntime/DerivedAsset.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TestSupport/Test.h>

#include "../Private/Layers/TerrainLayerEntry.h"
#include "../Private/Panel/Layers/TerrainLayerCommands.h"
#include "../Private/Panel/Layers/TerrainLayerListView.h"
#include "../Private/Panel/Layers/TerrainLayerRow.h"
#include "../Private/Panel/Layers/TerrainLayerText.h"
#include "../Private/Panel/Layers/TerrainLayerThumbnail.h"
#include "TerrainHoleMaterialTestSupport.h"
#include "TerrainLayerPreviewTestSupport.h"
#include "TerrainLayerRowsTestSupport.h"

namespace rocks::test::terrain_editor::layer_thumbnail_tests_file {

using namespace hole_material_support;
using namespace layer_preview_support;
using namespace layer_rows_support;

namespace {

constexpr ContextId ThumbnailSettingsContext{0x5468756d62536574ull, 1};

// 셸이 주는 썸네일 서비스와 에셋 관리자가 있는 패널이다. 지형의 머티리얼은 "Grass"만 쓴다.
struct ThumbnailScene : LayerRowsScene {
    explicit ThumbnailScene(AssetEnv& env) noexcept
        : LayerRowsScene(env), kinds(env.allocator, &env.types), extensions(env.allocator),
          renderer(env.allocator), store(env.allocator) {
    }

    bool StartThumbnails(AssetEnv& env, PreviewAssets& previews) noexcept {
        if (!tools.setup.catalog.AddAssetLoader() || !StartLayers(env)) {
            return false;
        }

        auto* loader = tools.setup.GetWorld().GetSubsystem<ComponentAssetLoader>();
        auto made = UniquePtr<editor::AssetThumbnailService>::TryMake(
            env.allocator, env.allocator,
            editor::AssetThumbnailService::Sources{.index = Session().Service().Index(),
                                                   .kinds = kinds,
                                                   .extensions = extensions,
                                                   .renderer = renderer,
                                                   .store = store});
        if (loader == nullptr || !loader->BindManager(*previews.manager.manager) || !made ||
            !MakeHoleMaterial(tools.setup, HoleMaskedPath, HoleMaskedId, true) ||
            !AddLayerNode(HoleMaskedId, 1, "Grass") ||
            !SetGroundMaterial(tools.setup, Info().Owner(), HoleMaskedId)) {
            return false;
        }

        thumbnails = Move(made.Value());
        return ShowPanel();
    }

    // 셸이 패널을 만들 때처럼 만들어 화면에 붙인다.
    bool ShowPanel() noexcept {
        const editor::PanelContext context{.allocator = allocator,
                                           .shaper = shaper,
                                           .assets = &Session(),
                                           .kinds = &kinds,
                                           .thumbnails = thumbnails.Get()};
        assets = TerrainEditorPanel::AssetsOf(context);
        return MakePanel() && Update() && ShowRows("Layers", "LayerList") && Show();
    }

    TerrainLayerListView& View() noexcept {
        auto* view = Part<TerrainLayerListView>(list);
        CHECK(view != nullptr);
        return *view;
    }

    AssetId Preview(StringView name) noexcept {
        const SharedPtr<TerrainLayerRow> row = View().FindRow(Layer(name));
        CHECK(row);
        return row ? row->Thumbnail()->Preview() : AssetId{};
    }

    editor::AssetKindRegistry kinds;
    editor::ShellExtensions extensions;
    ui::NullUiRenderer renderer;
    asset_thumbnail_test::FakeStore store;
    UniquePtr<editor::AssetThumbnailService> thumbnails;
};

AssetId PreviewOf(const AssetId& material, StringView layer) noexcept {
    auto id = DerivedAssetId({TerrainLayerPreviewGeneratorName, material, layer});
    CHECK(id);
    return id ? id.Value() : AssetId{};
}

} // namespace

// 묶음 색은 이름의 ASCII 대소문자만 가리지 않는다. 여러 byte 글자도 이름에 들어, 그런 이름끼리 같은
// 색이 되지 않는다.
TEST(TerrainLayerThumbnail_GroupColorKeepsNonAsciiNames) {
    TerrainLayerEntry entry;
    entry.hasLayerInfo = true;
    entry.blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    REQUIRE(entry.blendGroup.TryAssign("\uBC14\uC704Rock\uC0B0B"));
    const Optional<LinearColor> color = TerrainLayerGroupColor(entry);
    REQUIRE(color.HasValue());
    CHECK(color.Value() == TerrainLayerInfo::MakeUsageDebugColor("2:\uBC14\uC704rock\uC0B0b"));
}

// 셸이 준 것이 하나도 빠지지 않고 줄까지 간다.
TEST(TerrainLayerThumbnail_ShellServicesReachThePanel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    CHECK(scene.assets.assets == &scene.Session() && scene.assets.kinds == &scene.kinds);
    CHECK(scene.assets.thumbnails == scene.thumbnails.Get());
    CHECK(scene.View().Commands()->ShowsPreviews());
}

// 머티리얼이 쓰는 layer만 그리고, 그대로인 동안 다시 얻지 않는다. 머티리얼이 바뀌면 다른 조작
// 없이 따라간다.
TEST(TerrainLayerThumbnail_FollowsMaterial) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    PreviewRecipes& recipes = previews.recipes;
    CHECK(scene.Preview("Grass") == PreviewOf(HoleMaskedId, "grass"));
    CHECK(scene.Preview("Rock").IsNull() && scene.Preview("Bare").IsNull());
    CHECK(recipes.live == 1 && recipes.source == HoleMaskedId);

    const uint32 acquires = recipes.acquires;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Show());
    CHECK(recipes.acquires == acquires && recipes.live == 1);

    // 머티리얼을 고치기만 한다. 칠 도구에서도 줄이 따라온다.
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 2, "Rock"));
    scene.tools.setup.services.NotifyPackagesChanged(Span<const AssetId>(&HoleMaskedId, 1));
    REQUIRE(scene.Show());
    CHECK(scene.Preview("Rock") == PreviewOf(HoleMaskedId, "rock"));
    CHECK(recipes.acquires == acquires + 1 && recipes.live == 2);

    // 지형의 머티리얼을 바꾸면 옛 것을 놓는다.
    REQUIRE(MakeHoleMaterial(scene.tools.setup, HoleSolidPath, HoleSolidId, false));
    REQUIRE(scene.AddLayerNode(HoleSolidId, 1, "Grass"));
    REQUIRE(SetGroundMaterial(scene.tools.setup, scene.Info().Owner(), HoleSolidId));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Show());
    CHECK(scene.Preview("Grass") == PreviewOf(HoleSolidId, "grass"));
    CHECK(scene.Preview("Rock").IsNull() && recipes.live == 1);
}

// 표시 색이 그림을 대신하는 동안에는 쥐지 않는다. 보기를 되돌리면 다시 얻는다.
TEST(TerrainLayerThumbnail_ReleasesInLayerUsage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    TerrainWorldDisplay* display = scene.Mode()->Display();
    REQUIRE(display != nullptr && previews.recipes.live == 1);
    display->SetViewMode(TerrainViewMode::LayerUsage);
    REQUIRE(scene.Show());
    CHECK(previews.recipes.live == 0 && scene.Preview("Grass").IsNull());
    display->SetViewMode(TerrainViewMode::Normal);
    REQUIRE(scene.Show());
    CHECK(previews.recipes.live == 1);
    CHECK(scene.Preview("Grass") == PreviewOf(HoleMaskedId, "grass"));
}

// 프로젝트 설정을 끄고 켜면 패널이 바로 따른다.
TEST(TerrainLayerThumbnail_FollowsProjectSetting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(previews.recipes.live == 0);

    ObjectRegistry objects(env.allocator, env.types, ThumbnailSettingsContext, {});
    {
        config::ConfigContext settings(env.allocator, objects,
                                       {.mode = config::ConfigMode::Standard});
        REQUIRE(settings.Initialize());
        REQUIRE(settings.RegisterSettings<TerrainSettings>());
        REQUIRE(settings.RegisterSettings<TerrainEditorUserSettings>());
        REQUIRE(settings.Sync());
        scene.services.settings = &settings;
        REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
        REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Paint) && scene.ShowPanel());
        CHECK(previews.recipes.live == 1);
        const auto show = [&](StringView value) noexcept {
            return settings
                       .AddAssignment(config::ConfigLayer::Project, "test",
                                      "Engine.Terrain.displayTargetLayerThumbnails", value)
                       .IsOk() &&
                   settings.Sync().IsOk() && scene.Show();
        };
        REQUIRE(show("false"));
        CHECK(previews.recipes.live == 0 && scene.Preview("Grass").IsNull());
        REQUIRE(show("true"));
        CHECK(previews.recipes.live == 1);
        REQUIRE(scene.modes.Activate(editor::SelectionModeId));
        scene.services.settings = nullptr;
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
}

// 준비하지 못하면 종류 그림이고, 줄을 다시 맞춰도 같은 까닭은 layer마다 한 번만 알린다.
TEST(TerrainLayerThumbnail_WarnsOncePerLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    previews.recipes.error = ErrorCode::WrongContext;
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    CHECK(scene.Preview("Grass").IsNull());
    TerrainLayerCommands& commands = *scene.View().Commands();
    const Name grass = scene.Layer("Grass");
    const Name rock = scene.Layer("Rock");
    // 화면이 이미 알린 것이다.
    CHECK(!commands.NotePreviewResult(grass, ErrorCode::WrongContext));
    CHECK(commands.NotePreviewResult(grass, ErrorCode::OutOfMemory));
    CHECK(!commands.NotePreviewResult(rock, ErrorCode::None));
    CHECK(commands.NotePreviewResult(rock, ErrorCode::OutOfMemory));
    CHECK(!commands.NotePreviewResult(grass, ErrorCode::OutOfMemory));
    // 나은 뒤의 같은 오류는 새 오류다.
    CHECK(!commands.NotePreviewResult(grass, ErrorCode::None));
    CHECK(commands.NotePreviewResult(grass, ErrorCode::OutOfMemory));

    previews.recipes.error = ErrorCode::None;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Show());
    CHECK(scene.Preview("Grass") == PreviewOf(HoleMaskedId, "grass"));
}

// 그림 칸은 누름을 가로채지 않는다. 두 번 누르기는 TerrainLayerThumbnail이 받는다.
TEST(TerrainLayerThumbnail_PictureLetsClicksThrough) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    const SharedPtr<TerrainLayerRow> grass = scene.View().FindRow(scene.Layer("Grass"));
    REQUIRE(grass);
    TerrainLayerThumbnail& image = *grass->Thumbnail();
    ui::PointerEvent press =
        ThumbnailScene::PointerAt(image, ui::PointerEventType::Down, input::MouseButton::Left);
    CHECK(scene.app.HitTest(press.position) == &image);
    CHECK(!image.OnPointerEvent(press).handled);
    press.clickCount = 2;
    CHECK(image.OnPointerEvent(press).handled);
}

// 모드가 끝나면 줄이 남아 있어도 모두 놓는다.
TEST(TerrainLayerThumbnail_ReleasesWithTheMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PreviewAssets previews;
    REQUIRE(previews.Start());
    ThumbnailScene scene(env);
    REQUIRE(scene.StartThumbnails(env, previews));
    const SharedPtr<TerrainLayerRow> grass = scene.View().FindRow(scene.Layer("Grass"));
    REQUIRE(grass && previews.recipes.live == 1);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(previews.recipes.live == 0 && grass->Thumbnail()->Preview().IsNull());
    CHECK(!scene.View().Commands()->ShowsPreviews());
    REQUIRE(scene.Frame());
}

} // namespace rocks::test::terrain_editor::layer_thumbnail_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
