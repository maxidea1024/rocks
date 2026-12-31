// 지형 패널의 Sculpt 탭 시험이다(Docs/Design/Terrain 8.9.3절, 8.9.4절 — 에디터 데이터 빌드): 탭과
// 도구 막대, 도구와 붓마다 보이는 줄, 붓 종류와 감쇠 모양 단추, 붓 크기 칸의 범위와 undo, 선택
// 영역의 줄과 단추, 구멍을 낼 수 없는 지형의 주의 상자.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>

#include "TerrainHoleMaterialTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::sculpt_panel_tests_file {

using namespace panel_support;

namespace {

constexpr usize SculptTab = static_cast<usize>(TerrainToolMode::Sculpt);
constexpr usize PaintTab = static_cast<usize>(TerrainToolMode::Paint);

struct SculptPanelScene : PanelScene {
    using PanelScene::PanelScene;

    bool StartSculpt(AssetEnv& env) noexcept {
        return Start(env) && MakePanel() && Mode()->SetToolMode(TerrainToolMode::Sculpt) &&
               Update();
    }

    TerrainSculptValues Values() noexcept {
        TerrainSculptValues values;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { values = settings.sculpt; });
        return values;
    }

    bool IsToolBarShown(TerrainToolMode mode) noexcept {
        return panel->Tools(mode)->GetVisibility() == ui::Visibility::Visible;
    }
};

} // namespace

// 탭은 도구 막대를 바꾸고, 편집할 수 없으면 꺼진다.
TEST(TerrainSculptPanel_Tabs) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    ui::SegmentedControl& tabs = *scene.panel->ToolModes();
    REQUIRE(tabs.SegmentCount() == TerrainToolModeCount);
    CHECK(tabs.HasValue(static_cast<uint64>(TerrainToolMode::Manage)));
    CHECK(scene.IsToolBarShown(TerrainToolMode::Manage));
    CHECK(!scene.IsToolBarShown(TerrainToolMode::Sculpt));

    PressElement(*tabs.Segment(SculptTab));
    CHECK(mode.Tool() == TerrainToolKind::Sculpt);
    REQUIRE(scene.Update());
    CHECK(tabs.HasValue(static_cast<uint64>(TerrainToolMode::Sculpt)));
    CHECK(!scene.IsToolBarShown(TerrainToolMode::Manage));
    CHECK(scene.IsToolBarShown(TerrainToolMode::Sculpt));
    PressElement(*tabs.Segment(PaintTab));
    CHECK(mode.Tool() == TerrainToolKind::Paint);
    REQUIRE(scene.Update());
    CHECK(scene.IsToolBarShown(TerrainToolMode::Paint));
    CHECK(!scene.IsToolBarShown(TerrainToolMode::Sculpt));

    // 코드가 도구를 바꿔도 탭이 따라온다.
    REQUIRE(mode.SetTool(TerrainToolKind::Add) && scene.Update());
    CHECK(tabs.HasValue(static_cast<uint64>(TerrainToolMode::Manage)));

    scene.block = EditorModeBlock::Tryout;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(!tabs.Segment(0)->IsEnabled() && !tabs.Segment(SculptTab)->IsEnabled());
}

// 지형이 없으면 Manage 말고 모두 꺼진다.
TEST(TerrainSculptPanel_TabsNeedTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    ui::SegmentedControl& tabs = *scene.panel->ToolModes();
    CHECK(tabs.Segment(0)->IsEnabled() && !tabs.Segment(SculptTab)->IsEnabled());
    CHECK(!tabs.Segment(PaintTab)->IsEnabled());
}

TEST(TerrainSculptPanel_RowsFollowTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Rows().RootCount() == 6);
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(1, "Tool Settings", {{"strength"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "usesClay", "applyWithoutMoving"}}));
    CHECK(scene.HasEditLayers(3));
    CHECK(scene.HasCategory(5, "Target Layers", {{"Layers", "LayerList"}}));

    REQUIRE(mode.SetTool(TerrainToolKind::Erase) && scene.Update());
    // 붓이 하나뿐이면 고르는 줄이 없다.
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushShape"}}));
    CHECK(scene.HasCategory(1, "Tool Settings", {{"strength"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "applyWithoutMoving"}}));

    REQUIRE(mode.SetTool(TerrainToolKind::Smooth) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings",
                            {{"strength", "combinesLayers", "smoothRadius", "detailScale"}}));

    REQUIRE(mode.SetTool(TerrainToolKind::Flatten) && scene.Update());
    CHECK(scene.HasCategory(
        1, "Tool Settings",
        {{"strength", "combinesLayers", "flattenMode", "followsSlope", "picksEachTime",
          "flattenHeight", "showsFlattenPreview", "terraceInterval", "terraceSmoothness"}}));
    // 켜는 체크 상자는 그 줄 앞에 있고, 계단 줄은 고급이다.
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("flattenHeight"), item));
    CHECK(item.editConditionToggle == Optional<ui::CheckState>(ui::CheckState::Unchecked));
    CHECK(!item.advanced);
    // 같은 체크 상자를 따르는 격자 줄에는 상자가 없다.
    REQUIRE(scene.Rows().Describe(scene.RowKey("showsFlattenPreview"), item));
    CHECK(item.advanced && !item.editConditionToggle);
    REQUIRE(scene.Rows().Describe(scene.RowKey("terraceInterval"), item));
    CHECK(item.advanced);

    REQUIRE(mode.SetTool(TerrainToolKind::Noise) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings", {{"strength", "noiseMode", "noiseScale"}}));
}

TEST(TerrainSculptPanel_ErosionRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::Erosion) && scene.Update());
    REQUIRE(scene.Rows().RootCount() == 6);
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(1, "Tool Settings",
                            {{"strength", "combinesLayers", "erosionThreshold", "erosionIterations",
                              "erosionNoiseMode", "erosionNoiseScale", "usesLayerHardness"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "applyWithoutMoving"}}));

    REQUIRE(mode.SetTool(TerrainToolKind::HydroErosion) && scene.Update());
    CHECK(scene.HasCategory(1, "Tool Settings",
                            {{"strength", "combinesLayers", "rainAmount", "sedimentCapacity",
                              "hydroIterations", "rainMode", "rainScale", "hydroDetailScale"}}));
    // 마지막 다듬기는 켜는 체크 상자가 줄 앞에 있다.
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("hydroDetailScale"), item));
    CHECK(item.editConditionToggle == Optional<ui::CheckState>(ui::CheckState::Checked));
}

// 경사로에는 붓과 선택 영역의 줄이 없다. 단추는 두 점이 있어야 켜지고 도구와 같은 일을 한다.
TEST(TerrainSculptPanel_RampCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    REQUIRE(mode.SetTool(TerrainToolKind::Ramp) && scene.Update());
    REQUIRE(scene.Rows().RootCount() == 4);
    CHECK(scene.HasCategory(
        0, "Tool Settings",
        {{"RampHint", "RampButtons", "combinesLayers", "rampWidth", "rampSideFalloff"}}));
    CHECK(Part<ui::TextLabel>(scene.MakeCell("RampHint")) != nullptr);

    const SharedPtr<ui::Element> cell = scene.MakeCell("RampButtons");
    auto* reset = Part<ui::Button>(cell, 0);
    auto* add = Part<ui::Button>(cell, 1);
    REQUIRE(reset != nullptr && add != nullptr);
    REQUIRE(scene.Update());
    CHECK(reset->IsEnabled() && !add->IsEnabled());
    const auto place = [&scene](IntVec2 key) noexcept {
        CHECK(scene.Press(scene.At(key)));
        scene.Release(scene.At(key));
        CHECK(scene.Update());
    };
    place(IntVec2(0, 0));
    CHECK(!add->IsEnabled());
    place(IntVec2(2, 0));
    CHECK(add->IsEnabled());

    TransactionHistory& level = scene.tools.setup.History();
    const usize undo = level.UndoCount();
    PressElement(*add);
    CHECK(level.UndoCount() == undo + 1);
    CHECK(level.NextUndoTitle() == StringView("Terrain Editing: Add ramp"));
    REQUIRE(scene.Update());
    CHECK(add->IsEnabled());

    // 까닭은 창으로 알린다.
    REQUIRE(SetTerrainEditLayerLocked(
        scene.tools.setup.GetWorld(),
        PartsInfo(scene.tools.setup.GetWorld(), scene.tools.guid)->Owner(),
        scene.tools.target->EditLayer(), true));
    PressElement(*add);
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked);
    CHECK(level.UndoCount() == undo + 1);

    scene.block = EditorModeBlock::Tryout;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(!add->IsEnabled());
    scene.block = EditorModeBlock::None;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    PressElement(*reset);
    REQUIRE(scene.Update());
    CHECK(!add->IsEnabled());
}

// Mirror의 줄은 UE의 차례다. Apply는 선이 지형 안에 있어야 켜진다.
TEST(TerrainSculptPanel_MirrorCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::Mirror) && scene.Update());
    REQUIRE(scene.Rows().RootCount() == 4);
    CHECK(scene.HasCategory(
        0, "Tool Settings",
        {{"mirrorPoint", "mirror.operation", "MirrorButtons", "mirror.smoothingWidth"}}));
    const SharedPtr<ui::Element> cell = scene.MakeCell("MirrorButtons");
    auto* recenter = Part<ui::Button>(cell, 0);
    auto* apply = Part<ui::Button>(cell, 1);
    REQUIRE(recenter != nullptr && apply != nullptr);
    REQUIRE(scene.Update());
    CHECK(recenter->IsEnabled() && apply->IsEnabled());

    REQUIRE(mode.Settings().SetMirrorPoint(Vec2d(-3.0, 2.0), "Test") && scene.Update());
    CHECK(!apply->IsEnabled());
    PressElement(*recenter);
    REQUIRE(scene.Update());
    CHECK(apply->IsEnabled());
    CHECK(mode.Settings().History().NextUndoTitle() == StringView("Center Mirror Point"));

    TransactionHistory& level = scene.tools.setup.History();
    const usize undo = level.UndoCount();
    PressElement(*apply);
    CHECK(level.UndoCount() == undo + 1);
    CHECK(level.NextUndoTitle() == StringView("Terrain Editing: Mirror Terrain"));
    REQUIRE(scene.Update());

    // 까닭은 창으로 알린다.
    REQUIRE(SetTerrainEditLayerLocked(
        scene.tools.setup.GetWorld(),
        PartsInfo(scene.tools.setup.GetWorld(), scene.tools.guid)->Owner(),
        scene.tools.target->EditLayer(), true));
    PressElement(*apply);
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked);
    CHECK(level.UndoCount() == undo + 1);
}

// Copy/Paste의 줄은 UE의 차례다. Region 붓에는 세기와 크기가 없다.
TEST(TerrainSculptPanel_RegionCopyRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::CopyPaste) && scene.Update());
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(
        1, "Tool Settings",
        {{"RegionCopy", "RegionFit", "RegionFitHeights", "RegionClear", "RegionFiles", "strength",
          "pasteMode", "copiesAllLayers", "regionLocation", "regionRotation", "regionSize", "snap",
          "smoothsEdge"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "applyWithoutMoving"}}));

    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Region) && scene.Update());
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind"}}));
    CHECK(scene.HasCategory(1, "Tool Settings",
                            {{"RegionCopy", "RegionFit", "RegionFitHeights", "RegionClear",
                              "RegionFiles", "pasteMode", "copiesAllLayers", "regionLocation",
                              "regionRotation", "regionSize", "snap", "smoothsEdge"}}));
    CHECK(scene.HasCategory(2, "Brush Settings", {{"brushFalloff"}}));
}

TEST(TerrainSculptPanel_RegionCopyCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::CopyPaste) && scene.Update());
    const SharedPtr<ui::Element> cells[] = {
        scene.MakeCell("RegionCopy"), scene.MakeCell("RegionFit"),
        scene.MakeCell("RegionFitHeights"), scene.MakeCell("RegionClear")};
    ui::Button* buttons[] = {Part<ui::Button>(cells[0]), Part<ui::Button>(cells[1]),
                             Part<ui::Button>(cells[2]), Part<ui::Button>(cells[3])};
    for (const ui::Button* button : buttons) {
        REQUIRE(button != nullptr);
    }

    REQUIRE(scene.Update());
    CHECK(buttons[0]->IsEnabled() && !buttons[1]->IsEnabled());
    CHECK(!buttons[2]->IsEnabled() && !buttons[3]->IsEnabled());
    PressElement(*buttons[0]);
    REQUIRE(scene.Update());
    CHECK(mode.HasCopiedRegion() && buttons[2]->IsEnabled() && buttons[3]->IsEnabled());
    const usize undo = scene.SettingsUndo();
    PressElement(*buttons[2]);
    CHECK(scene.SettingsUndo() == undo + 1);
    PressElement(*buttons[3]);
    REQUIRE(scene.Update());
    CHECK(!mode.HasCopiedRegion() && !buttons[2]->IsEnabled());

    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    // 고른 영역이 생기면 줄을 다시 짓는다. 새 칸을 본다.
    const SharedPtr<ui::Element> fitCell = scene.MakeCell("RegionFit");
    auto* fit = Part<ui::Button>(fitCell);
    REQUIRE(fit != nullptr);
    CHECK(fit->IsEnabled());
    PressElement(*fit);
    CHECK(mode.Settings().History().NextUndoTitle() == StringView("Fit Gizmo to Selected Regions"));

    // 간격 칸은 상자도 함께 맞춘다. undo는 하나다.
    const SharedPtr<ui::Element> cell = scene.MakeCell("snap");
    auto* combo = Part<ui::TextComboBox>(cell);
    REQUIRE(combo != nullptr && combo->SelectedIndex() == 0);
    const usize before = scene.SettingsUndo();
    REQUIRE(combo->Select(2, ui::SelectionCause::Pointer));
    CHECK(scene.SettingsUndo() == before + 1);
    CHECK(mode.Settings().History().NextUndoTitle() == StringView("Change Region Gizmo Snap"));
    REQUIRE(mode.Settings().History().Undo() && scene.Update());
    CHECK(combo->SelectedIndex() == 0);
}

TEST(TerrainSculptPanel_RowsFollowBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Alpha) && scene.Update());
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind"}}));
    CHECK(scene.HasCategory(1, "Tool Settings", {{"strength"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "usesClay", "applyWithoutMoving", "brushTexture",
                              "channel", "followsStroke", "rotation"}}));

    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Pattern) && scene.Update());
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind"}}));
    CHECK(scene.HasCategory(
        2, "Brush Settings",
        {{"BrushRadius", "brushFalloff", "usesClay", "applyWithoutMoving", "brushTexture",
          "channel", "usesWorldSpace", "scale", "rotation", "panU", "panV"}}));

    // World 자리로 바꾸면 자리 줄만 바뀐다.
    TerrainBrushImageValues image;
    image.usesWorldSpace = true;
    REQUIRE(mode.Settings().SetBrushImage(image, "Test") && scene.Update());
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "usesClay", "applyWithoutMoving",
                              "brushTexture", "channel", "usesWorldSpace", "origin",
                              "worldRotation", "centersOnOrigin", "repeatSize"}}));

    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Component) && scene.Update());
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"brushComponentSize", "includesBorder", "applyWithoutMoving"}}));

    // 점토는 Sculpt 도구만 쓴다.
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth) && mode.SetBrushKind(TerrainBrushKind::Alpha) &&
            scene.Update());
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "applyWithoutMoving", "brushTexture", "channel",
                              "followsStroke", "rotation"}}));
}

TEST(TerrainSculptPanel_BrushKindButtons) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    const SharedPtr<ui::Element> cell = scene.MakeCell("BrushKind");
    auto* kinds = Part<ui::SegmentedControl>(cell);
    REQUIRE(kinds != nullptr && kinds->SegmentCount() == TerrainBrushKindCount - 1);
    CHECK(kinds->HasValue(static_cast<uint64>(TerrainBrushKind::Circle)));
    PressElement(*kinds->Segment(static_cast<usize>(TerrainBrushKind::Component)));
    CHECK(mode.BrushKind() == TerrainBrushKind::Component);
    // 붓 종류는 저장하지 않는 값이라 undo가 없다.
    CHECK(scene.SettingsUndo() == 0);

    // 도구마다 쓸 수 있는 붓만 있다.
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth) && scene.Update());
    const SharedPtr<ui::Element> smooth = scene.MakeCell("BrushKind");
    kinds = Part<ui::SegmentedControl>(smooth);
    REQUIRE(kinds != nullptr && kinds->SegmentCount() == TerrainBrushKindCount - 2);
    CHECK(kinds->HasValue(static_cast<uint64>(TerrainBrushKind::Circle)));
}

// 선택 영역이 있을 때만 mask 줄이 보인다.
TEST(TerrainSculptPanel_MaskRowsNeedRegion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    CHECK(scene.RowKey("usesRegion") == 0);
    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    REQUIRE(scene.Rows().RootCount() == 7);
    CHECK(scene.HasCategory(3, "Select Mask", {{"ClearRegion", "usesRegion", "invertsRegion"}}));
    // 구멍은 영역을 따르지만 설정은 보이지 않는다(UE).
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility) && scene.Update());
    CHECK(scene.RowKey("usesRegion") == 0 && scene.RowKey("ClearRegion") == 0);
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Sculpt));
    scene.tools.Selection().ClearRegion();
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(scene.Rows().RootCount() == 6);
}

// Mask 도구의 영역 줄은 늘 보이고, 단추는 영역이 있어야 켜진다.
TEST(TerrainSculptPanel_RegionToolRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Mask) && scene.Update());
    REQUIRE(scene.Rows().RootCount() == 4);
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(1, "Tool Settings", {{"strength"}}));
    CHECK(scene.HasCategory(2, "Brush Settings",
                            {{"BrushRadius", "brushFalloff", "applyWithoutMoving"}}));
    CHECK(scene.HasCategory(3, "Select Mask", {{"ClearRegion", "usesRegion", "invertsRegion"}}));

    const SharedPtr<ui::Element> cell = scene.MakeCell("ClearRegion");
    auto* clear = Part<ui::Button>(cell);
    REQUIRE(clear != nullptr);
    REQUIRE(scene.Update());
    CHECK(!clear->IsEnabled());
    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(clear->IsEnabled());
    TransactionHistory& level = scene.tools.setup.History();
    const usize undo = level.UndoCount();
    PressElement(*clear);
    REQUIRE(scene.Update());
    CHECK(!clear->IsEnabled() && !scene.Mode()->HasSelectedRegion());
    CHECK(level.UndoCount() == undo + 1);
    REQUIRE(level.Undo() && scene.Settle() && scene.Update());
    CHECK(clear->IsEnabled());
}

// 구멍을 보일 수 없는 component가 있으면 주의 상자가 보인다.
TEST(TerrainSculptPanel_HoleRows) {
    using namespace hole_material_support;
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    scene.tools.setup.level.extraTypes = &RegisterHoleTypes;
    REQUIRE(scene.StartSculpt(env));
    ServiceTerrainScene& setup = scene.tools.setup;
    REQUIRE(MakeHoleMaterial(setup, HoleMaskedPath, HoleMaskedId, true));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility) && scene.Update());
    REQUIRE(scene.Rows().RootCount() == 5);
    CHECK(scene.HasCategory(0, "Terrain Editor", {{"BrushKind", "BrushShape"}}));
    CHECK(scene.HasCategory(1, "Brush Settings", {{"BrushRadius", "brushFalloff"}}));
    CHECK(scene.HasCategory(4, "Target Layers",
                            {{"restriction", "HoleNotice", "Layers", "LayerList"}}));
    CHECK(Part<ui::NoticeBox>(scene.MakeCell("HoleNotice")) != nullptr);

    const ObjectHandle owner = PartsInfo(setup.GetWorld(), scene.tools.guid)->Owner();
    REQUIRE(SetGroundMaterial(setup, owner, HoleMaskedId));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("HoleNotice") == 0);
    CHECK(scene.HasCategory(4, "Target Layers", {{"restriction", "Layers", "LayerList"}}));
}

TEST(TerrainSculptPanel_BrushShapeButtons) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    const SharedPtr<ui::Element> cell = scene.MakeCell("BrushShape");
    auto* shapes = Part<ui::SegmentedControl>(cell);
    REQUIRE(shapes != nullptr && shapes->SegmentCount() == 4);
    CHECK(shapes->HasValue(static_cast<uint64>(TerrainBrushShape::Smooth)));
    PressElement(*shapes->Segment(3));
    CHECK(scene.Values().brushShape == TerrainBrushShape::Tip);
    CHECK(scene.SettingsUndo() == 1);
    CHECK(scene.Mode()->Settings().History().NextUndoTitle() ==
          StringView("Change Brush Falloff Type"));
    REQUIRE(scene.Mode()->Settings().History().Undo() && scene.Update());
    CHECK(shapes->HasValue(static_cast<uint64>(TerrainBrushShape::Smooth)));
}

TEST(TerrainSculptPanel_BrushRadius) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SculptPanelScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TransactionHistory& history = scene.Mode()->Settings().History();
    const SharedPtr<ui::Element> cell = scene.MakeCell("BrushRadius");
    auto* entry = Part<ui::NumericEntryBox>(cell);
    REQUIRE(entry != nullptr && entry->Spin() != nullptr);
    CHECK(entry->Value() == Optional<double>(2048.0));

    // 손으로는 끌기의 최대값보다 크게 넣을 수 있고, 입력의 최대값에서 잘린다.
    REQUIRE(TypeNumber(*entry, "20000 cm"));
    CHECK(scene.Values().brushRadius == 20000.0f && scene.SettingsUndo() == 1);
    REQUIRE(TypeNumber(*entry, "90000 cm"));
    CHECK(scene.Values().brushRadius == 65536.0f && scene.SettingsUndo() == 2);
    REQUIRE(scene.Update());
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("BrushRadius"), item));
    CHECK(item.customResetVisible);
    scene.Rows().OnResetToDefault(scene.RowKey("BrushRadius"));
    CHECK(scene.Values().brushRadius == 2048.0f && scene.SettingsUndo() == 3);
    REQUIRE(scene.Update());
    CHECK(entry->Value() == Optional<double>(2048.0));

    // 끌기 하나가 undo 하나다. 키로 바꾼 값도 칸이 따라온다.
    ui::SpinBox& spin = *entry->Spin();
    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    for (const float at : {-40.0f, -80.0f, -120.0f}) {
        (void)spin.OnPointerEvent({.type = ui::PointerEventType::Move, .position = {at, 4.0f}});
        REQUIRE(scene.Update());
    }

    CHECK(history.IsOpen());
    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Up, .position = {-120.0f, 4.0f}});
    CHECK(!history.IsOpen() && scene.SettingsUndo() == 4);
    CHECK(scene.Values().brushRadius < 2048.0f);
    CHECK(history.NextUndoTitle() == StringView("Change Brush Size"));
    REQUIRE(history.Undo());
    scene.Mode()->StepBrushSize(1);
    REQUIRE(scene.Update());
    CHECK(entry->Value() == Optional<double>(static_cast<double>(scene.Values().brushRadius)));
    CHECK(scene.Values().brushRadius > 2048.0f);
}

} // namespace rocks::test::terrain_editor::sculpt_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
