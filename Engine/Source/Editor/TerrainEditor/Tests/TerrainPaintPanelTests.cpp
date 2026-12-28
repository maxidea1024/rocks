// 지형 패널의 Paint 탭 시험이다(Docs/Design/Terrain 8.10.3절 — 에디터 데이터 빌드): 도구마다 보이는
// 줄, 이 탭의 붓 크기 칸, Flatten 방식 단추, layer 수에 제한이 없다는 안내.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/SegmentedControl.h>

#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::paint_panel_tests_file {

using namespace panel_support;

namespace {

struct PaintPanelScene : PanelScene {
    explicit PaintPanelScene(AssetEnv& env) noexcept : PanelScene(env) {
        tools.withPaintLayers = true;
    }

    bool StartPaint(AssetEnv& env) noexcept {
        return Start(env) && MakePanel() && Mode()->SetToolMode(TerrainToolMode::Paint) && Update();
    }

    TerrainToolDocument& Document() noexcept {
        return Mode()->Settings();
    }

    TerrainPaintValues Paint() noexcept {
        TerrainPaintValues values;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { values = settings.paint; });
        return values;
    }

    TerrainFlattenMode Flatten() noexcept {
        TerrainFlattenMode mode = TerrainFlattenMode::Both;
        WithSettings([&](const TerrainToolSettings& settings) noexcept {
            mode = settings.sculpt.flattenMode;
        });
        return mode;
    }
};

} // namespace

TEST(TerrainPaintPanel_RowsFollowTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintPanelScene scene(env);
    REQUIRE(scene.StartPaint(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Rows().RootCount() == 6);
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(1, "Tool Settings", {{"paintStrength", "targetValue"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "paintFalloff", "paintWithoutMoving"}}));
    CHECK(scene.HasEditLayers(3));
    CHECK(scene.HasCategory(
        5, "Target Layers",
        {{"restriction", "exclusiveMode", "layerInfoFolder", "Layers", "LayerList"}}));
    // 켜는 체크 상자는 그 줄 앞에 있다.
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("targetValue"), item));
    CHECK(item.editConditionToggle == Optional<ui::CheckState>(ui::CheckState::Unchecked));

    REQUIRE(mode.SetTool(TerrainToolKind::PaintSmooth) && scene.Update());
    CHECK(
        scene.HasCategory(1, "Tool Settings", {{"paintStrength", "smoothRadius", "detailScale"}}));
    CHECK(scene.HasCategory(5, "Target Layers",
                            {{"restriction", "layerInfoFolder", "Layers", "LayerList"}}));
    REQUIRE(mode.SetTool(TerrainToolKind::PaintFlatten) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings", {{"paintStrength", "paintFlattenMode"}}));
    REQUIRE(mode.SetTool(TerrainToolKind::PaintNoise) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings",
                            {{"paintStrength", "targetValue", "noiseMode", "noiseScale"}}));
    REQUIRE(mode.SetTool(TerrainToolKind::PaintMask) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings", {{"paintStrength"}}));
    CHECK(scene.HasCategory(3, "Select Mask", {{"ClearRegion", "usesRegion", "invertsRegion"}}));
    CHECK(scene.RowKey("restriction") == 0);

    // Component 붓에는 크기와 감쇠 대신 칸 수의 줄이 있다.
    REQUIRE(mode.SetTool(TerrainToolKind::Paint) &&
            mode.SetBrushKind(TerrainBrushKind::Component) && scene.Update());
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"brushComponentSize", "includesBorder", "paintWithoutMoving"}}));
}

// 붓 크기 칸은 이 탭의 값을 보이고 고친다.
TEST(TerrainPaintPanel_BrushRadius) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintPanelScene scene(env);
    REQUIRE(scene.StartPaint(env));
    const SharedPtr<ui::Element> cell = scene.MakeCell("BrushRadius");
    auto* box = Part<ui::NumericEntryBox>(cell);
    REQUIRE(box != nullptr);
    TerrainPaintValues values = scene.Paint();
    values.brushRadius = 700.0f;
    REQUIRE(scene.Document().SetPaint(values, "Test") && scene.Update());
    CHECK(box->Value() == Optional<double>(700.0));
    const usize undo = scene.Document().History().UndoCount();
    REQUIRE(TypeNumber(*box, "450"));
    CHECK(scene.Paint().brushRadius == 450.0f);
    CHECK(scene.Document().History().UndoCount() == undo + 1);
    scene.WithSettings([](const TerrainToolSettings& settings) noexcept {
        CHECK(settings.sculpt.brushRadius == TerrainSculptValues{}.brushRadius);
    });
}

// 높이만의 방식이 골라져 있으면 Both로 보이고, 단추는 두 탭이 함께 쓰는 값을 바꾼다.
TEST(TerrainPaintPanel_FlattenModes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintPanelScene scene(env);
    REQUIRE(scene.StartPaint(env));
    TerrainSculptValues values;
    values.flattenMode = TerrainFlattenMode::Terrace;
    REQUIRE(scene.Document().SetSculpt(values, "Test"));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::PaintFlatten) && scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("paintFlattenMode");
    auto* modes = Part<ui::SegmentedControl>(cell);
    REQUIRE(modes != nullptr && modes->SegmentCount() == 3);
    CHECK(modes->HasValue(static_cast<uint64>(TerrainFlattenMode::Both)));
    CHECK(scene.Flatten() == TerrainFlattenMode::Terrace);
    PressElement(*modes->Segment(1));
    REQUIRE(scene.Update());
    CHECK(scene.Flatten() == TerrainFlattenMode::Raise);
    CHECK(modes->HasValue(static_cast<uint64>(TerrainFlattenMode::Raise)));
}

TEST(TerrainPaintPanel_NoLimitNotice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaintPanelScene scene(env);
    REQUIRE(scene.StartPaint(env));
    CHECK(scene.RowKey("NoLimitNotice") == 0);
    TerrainPaintValues values = scene.Paint();
    values.restriction = TerrainPaintingRestriction::LayerCount;
    REQUIRE(scene.Document().SetPaint(values, "Test") && scene.Update());
    CHECK(scene.HasCategory(5, "Target Layers",
                            {{"restriction", "exclusiveMode", "NoLimitNotice", "layerInfoFolder",
                              "Layers", "LayerList"}}));
    CHECK(Part<ui::NoticeBox>(scene.MakeCell("NoLimitNotice")) != nullptr);

    World& world = scene.tools.setup.GetWorld();
    const ObjectHandle owner = PartsInfo(world, scene.tools.guid)->Owner();
    REQUIRE(world.With<TerrainProxy>(
        owner, [](TerrainProxy& proxy) noexcept { proxy.maxPaintedLayersPerComponent = 2; }));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("NoLimitNotice") == 0);
}

} // namespace rocks::test::terrain_editor::paint_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
