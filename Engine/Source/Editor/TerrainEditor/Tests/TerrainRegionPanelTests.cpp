// region 격자의 화면 시험이다(Docs/Design/Terrain 9.8.5절 TN12b3 — 에디터 데이터 빌드): New의 줄과
// 새 지형, 미리보기의 선, Resize의 격자만 바꾸기와 undo의 선택, 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Tools/TerrainPreviewColors.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::region_panel_tests_file {

using namespace panel_support;

namespace {

struct RegionPanelScene : PanelScene {
    using PanelScene::PanelScene;

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    // 레벨의 월드 스트리밍을 켜거나 끈다.
    bool SetStreaming(bool isEnabled) noexcept {
        World& world = tools.setup.GetWorld();
        auto scope = Level().BeginUnrecorded();
        if (!scope ||
            !world.With<WorldSettings>(world.LevelWorldSettings(tools.setup.level.levels->Level()),
                                       [&](WorldSettings& settings) noexcept {
                                           settings.streaming.enabled = isEnabled;
                                       })) {
            return false;
        }

        modes.RequestUpdate();
        return true;
    }

    // 대상 지형의 region 수다. 주인은 세지 않는다.
    usize RegionCount() noexcept {
        const TerrainInfo* info = PartsInfo(tools.setup.GetWorld(), Mode()->TerrainGuid());
        return info != nullptr ? info->RegionCount() : 0;
    }

    int32 GridSize() noexcept {
        const Optional<int32> size = Mode()->CurrentGridSize();
        return size ? *size : -1;
    }

    int32 WantedGrid() noexcept {
        int32 size = -1;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { size = settings.resizeGridSize; });
        return size;
    }
};

usize CountRegionLines(const editor::SceneViewElements& elements) noexcept {
    usize count = 0;
    for (const auto& line : elements.Lines(render::RenderDepthGroup::Foreground)) {
        count += line.color == TerrainPreviewColors::Edge ? 1 : 0;
    }

    return count;
}

} // namespace

// New의 줄은 레벨이 스트리밍을 켰을 때만 보이고, 새 지형은 그 격자의 region을 갖는다. 꺼진 레벨의
// 새 지형에는 region이 없다.
TEST(TerrainRegionPanel_NewTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionPanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.Tool() == TerrainToolKind::New);
    CHECK(!mode.IsStreamingLevel() && scene.RowKey("newRegionGridSize") == 0);

    REQUIRE(mode.Settings().SetPlacement({.componentCount = IntVec2(5, 2),
                                          .location = Vec3d(0.0, 0.0, 0.0),
                                          .rotation = 0.0,
                                          .scale = Vec3d(100.0, 100.0, 100.0)}));
    // 바깥의 변 넷뿐이다. region의 선은 component의 선 가운데 색이 다른 것이다.
    editor::SceneViewElements plain(env.allocator);
    REQUIRE(mode.AppendElements(*scene.view, plain));
    CHECK(CountRegionLines(plain) == 4);

    REQUIRE(scene.SetStreaming(true) && scene.Update());
    CHECK(mode.IsStreamingLevel() && scene.RowKey("newRegionGridSize") != 0);
    editor::SceneViewElements divided(env.allocator);
    REQUIRE(mode.AppendElements(*scene.view, divided));
    // x = 2, 4의 두 선이다. y는 region 한 칸뿐이다.
    CHECK(CountRegionLines(divided) == 6);

    REQUIRE(mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    REQUIRE(scene.Settle());
    CHECK(scene.GridSize() == TerrainRegionGrid::DefaultSize && scene.RegionCount() == 3);
    CHECK(PartsInfo(scene.tools.setup.GetWorld(), mode.TerrainGuid())->ComponentCount() == 10);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(mode.Tool() == TerrainToolKind::New);

    REQUIRE(scene.SetStreaming(false) && scene.Update());
    CHECK(scene.RowKey("newRegionGridSize") == 0);
    mode.CreateNewTerrain();
    REQUIRE(scene.Settle());
    CHECK(scene.GridSize() == 0 && scene.RegionCount() == 0);
}

// Resize에서 격자만 바꾸면 같은 지형이 새 region을 갖는다. component의 선택은 적용과 undo와 redo를
// 따라온다.
TEST(TerrainRegionPanel_ResizeGridOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionPanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    const IntVec2 picked(1, 1);
    scene.Press(scene.At(picked));
    scene.Release(scene.At(picked));
    REQUIRE(scene.tools.IsSelected(picked) && mode.SelectedComponentCount() == 1);

    REQUIRE(mode.SetTool(TerrainToolKind::Resize) && scene.MakePanel() && scene.Update());
    CHECK(scene.WantedGrid() == 0 && mode.ResizeRefusal() == TerrainResizeRefusal::SameSize);
    const SharedPtr<ui::Element> gridCell = scene.MakeCell("ResizeRegionGridSize");
    const SharedPtr<ui::Element> applyCell = scene.MakeCell("ResizeApply");
    auto* original = Part<ui::TextLabel>(gridCell);
    auto* wanted = Part<ui::NumericEntryBox>(gridCell);
    auto* apply = Part<ui::Button>(applyCell);
    REQUIRE(original != nullptr && wanted != nullptr && apply != nullptr);
    CHECK(PanelShowsAs(original->BoundText(), "None") && !apply->IsEnabled());

    REQUIRE(TypeNumber(*wanted, "2") && scene.Update());
    CHECK(scene.WantedGrid() == 2 && scene.SettingsUndo() == 1);
    CHECK(mode.ResizeRefusal() == TerrainResizeRefusal::None && apply->IsEnabled());
    const Guid terrain = mode.TerrainGuid();
    const usize undo = scene.Level().UndoCount();
    const ObjectHandle before = scene.tools.Component(picked);
    PressElement(*apply);
    REQUIRE(scene.Update());
    CHECK(!mode.HasResizeFailed() && mode.TerrainGuid() == terrain);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Change Terrain Region Grid"));
    // component 3×2가 region 둘로 나뉜다.
    CHECK(scene.GridSize() == 2 && scene.RegionCount() == 2);
    CHECK(PanelShowsAs(original->BoundText(), "2") && !apply->IsEnabled());
    CHECK(!(scene.tools.Component(picked) == before));
    CHECK(scene.tools.IsSelected(picked) && mode.SelectedComponentCount() == 1);

    REQUIRE(scene.Level().Undo() && scene.Update());
    CHECK(scene.GridSize() == 0 && scene.RegionCount() == 0);
    CHECK(scene.tools.IsSelected(picked) && mode.SelectedComponentCount() == 1);
    // 고른 새 값은 그대로라 다시 적용할 수 있다.
    CHECK(scene.WantedGrid() == 2 && apply->IsEnabled());
    REQUIRE(scene.Level().Redo() && scene.Update());
    CHECK(scene.GridSize() == 2 && scene.RegionCount() == 2);
    CHECK(scene.tools.IsSelected(picked) && mode.SelectedComponentCount() == 1);
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// component 크기까지 바꾸면 Resize 하나가 둘을 함께 바꾼다. 새 값은 새 지형에서 시작한다.
TEST(TerrainRegionPanel_ResizeWithGrid) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionPanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::Resize) && scene.Settle());
    REQUIRE(mode.Settings().SetResizeSections(15, 1, "Test"));
    REQUIRE(mode.Settings().SetResizeGrid(1, "Test"));
    CHECK(mode.Settings().SetResizeGrid(-1, "Test").Error() == ErrorCode::InvalidArgument);
    const Guid old = mode.TerrainGuid();
    const usize undo = scene.Level().UndoCount();
    mode.ApplyResize();
    REQUIRE(scene.Settle());
    CHECK(!(mode.TerrainGuid() == old) && scene.Level().UndoCount() == undo + 1);
    // 22×15 정점은 15 quad component 2×1이 된다.
    CHECK(scene.GridSize() == 1 && scene.RegionCount() == 2 && scene.WantedGrid() == 1);

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(mode.TerrainGuid() == old && scene.GridSize() == 0 && scene.WantedGrid() == 0);
}

// 스트리밍을 켠 레벨의 지형에 region이 없으면 알린다. 바꿀 수 없는 까닭이 있으면 그것을 보인다.
TEST(TerrainRegionPanel_NoRegionsNotice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionPanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::Resize) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> applyCell = scene.MakeCell("ResizeApply");
    auto* notice = Part<ui::NoticeBox>(applyCell);
    REQUIRE(notice != nullptr);
    CHECK(notice->GetVisibility() == ui::Visibility::Collapsed);

    REQUIRE(scene.SetStreaming(true) && scene.Update());
    CHECK(notice->GetVisibility() == ui::Visibility::Visible);
    CHECK(notice->Kind() == ui::NoticeKind::Info);
    REQUIRE(mode.Settings().SetResizeGrid(2, "Test"));
    mode.ApplyResize();
    REQUIRE(scene.Update());
    CHECK(notice->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(!TerrainNoRegionsText().IsEmpty());
}

} // namespace rocks::test::terrain_editor::region_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
