// 식생 모드 패널의 틀, 도구 줄, 붓 설정, 필터의 시험이다(Docs/Design/Foliage 11.11절, 11.14절
// FL3a6a).
#include "FoliagePanelTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>

namespace rocks::test::foliage_editor_panel_tests_file {

namespace {

using namespace rocks::test::foliage_panel_support;

// 도구마다 보여야 하는 것이다(11.8절).
struct ShownOptions {
    StringView tool;
    bool size;
    bool density;
    bool placing;
    bool filters;
    bool terrain;
};

} // namespace

// 단추는 막대 셋에 UE의 차례로 놓이고, 아이콘과 툴팁이 모두 있다. 고른 도구의 이름이 보인다.
TEST(FoliageEditor_PanelShowsTools) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    constexpr StringView Names[] = {"Select",  "All",    "Deselect", "Invalid", "Lasso", "Paint",
                                    "Reapply", "Single", "Fill",     "Erase",   "Remove"};
    constexpr usize Counts[] = {5, 5, 1};
    ui::WrapStack& row = *scene.Panel().Tools();
    REQUIRE(row.ChildCount() == 3);
    usize next = 0;
    for (usize bar = 0; bar < row.ChildCount(); ++bar) {
        const auto& tools = static_cast<const ui::ToolBar&>(*row.ChildAt(bar));
        REQUIRE(tools.BlockCount() == Counts[bar]);
        for (usize index = 0; index < tools.BlockCount(); ++index) {
            const ui::ToolBarBlock& block = *tools.BlockAt(index);
            CHECK(SaysText(block.label, Names[next++]));
            CHECK(!block.toolTip.IsEmpty() && !(block.icon == ui::VectorImageKey{}));
        }
    }

    CHECK(scene.IsChecked("Paint") && !scene.IsChecked("Erase"));
    CHECK(SaysText(scene.Panel().ToolName()->BoundText(), "Paint"));
    REQUIRE(scene.PressTool("Erase"));
    CHECK(scene.Mode()->Session().Tool() == FoliageToolKind::Erase);
    CHECK(scene.IsChecked("Erase") && !scene.IsChecked("Paint"));
    CHECK(SaysText(scene.Panel().ToolName()->BoundText(), "Erase"));
}

// 고르기와 지우기는 고른 것이 있을 때만 듣고, 지우기는 되돌리기 하나다.
TEST(FoliageEditor_PanelCommandsFollowTheSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    REQUIRE(scene.Settle() && scene.Document().History().Reset() && scene.Open());
    const usize placed = scene.CountBushes();
    CHECK(placed > 0 && !scene.CanPress("Deselect") && !scene.CanPress("Remove"));

    REQUIRE(scene.PressTool("All"));
    CHECK(scene.Mode()->Session().Selection().Count() == placed);
    REQUIRE(scene.PressTool("Deselect"));
    CHECK(scene.Mode()->Session().Selection().IsEmpty() && !scene.CanPress("Remove"));
    REQUIRE(scene.PressTool("All") && scene.Document().History().Reset());
    REQUIRE(scene.PressTool("Remove") && scene.Settle());
    CHECK(scene.CountBushes() == 0 && scene.Document().History().UndoCount() == 1);
    CHECK(!scene.CanPress("Remove"));
}

// 도구가 쓰는 설정만 보인다.
TEST(FoliageEditor_PanelShowsWhatTheToolUses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    constexpr ShownOptions Cases[] = {
        {"Select", false, false, false, false, false}, {"Lasso", true, false, false, true, true},
        {"Paint", true, true, true, true, true},       {"Reapply", true, false, false, true, true},
        {"Single", true, true, true, true, true},      {"Fill", false, false, false, true, false},
        {"Erase", true, true, false, true, true},
    };
    FoliageToolOptions& options = scene.Options();
    for (const ShownOptions& each : Cases) {
        REQUIRE(scene.PressTool(each.tool));
        CHECK(IsShown(options.BrushArea()) == each.size);
        CHECK(IsShown(options.BrushSize()) == each.size);
        CHECK(IsShown(options.PaintDensity()) == each.density);
        CHECK(IsShown(options.EraseDensity()) == each.density);
        CHECK(IsShown(options.PlacesOne()) == each.placing);
        CHECK(IsShown(options.Placement()) == each.placing);
        CHECK(IsShown(options.FilterArea()) == each.filters);
        CHECK(IsShown(options.TerrainFilter()) == each.terrain);
        // 하나씩 놓을 때는 붓이 없다.
        CHECK(options.BrushSize()->IsEnabled() == (each.tool != StringView("Single")));
    }
}

// 칸에 친 값은 바로 모드의 값이 되고 되돌리기에 남지 않는다. 단축키로 바꾼 값도 따라온다. 범위
// 밖은 자른다.
TEST(FoliageEditor_PanelNumbersFollowTheMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    FoliageToolOptions& options = scene.Options();
    REQUIRE(TypeNumber(*options.BrushSize(), "300") && scene.Show());
    CHECK(scene.Values().brushSize == 300.0f);
    REQUIRE(TypeNumber(*options.BrushSize(), "2 m") && scene.Show());
    CHECK(scene.Values().brushSize == 200.0f);
    REQUIRE(TypeNumber(*options.PaintDensity(), "7") && scene.Show());
    CHECK(scene.Values().paintDensity == 1.0f && *options.PaintDensity()->Value() == 1.0);
    REQUIRE(TypeNumber(*options.EraseDensity(), "0.25") && scene.Show());
    CHECK(scene.Values().eraseDensity == 0.25f);
    CHECK(scene.Document().History().UndoCount() == 0);

    scene.Mode()->StepBrushSize(1.0f);
    REQUIRE(scene.Show());
    CHECK(scene.Values().brushSize > 200.0f);
    CHECK(*options.BrushSize()->Value() == static_cast<double>(scene.Values().brushSize));
}

// 하나씩 놓기를 켜면 붓의 칸이 꺼지고 차례를 고를 수 있다. Single에서 끄면 Paint가 된다.
TEST(FoliageEditor_PanelPlacesOneAtATime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    FoliageToolOptions& options = scene.Options();
    CHECK(options.PlacesOne()->GetState() == ui::CheckState::Unchecked);
    CHECK(options.PaintDensity()->IsEnabled() && !options.Placement()->IsEnabled());
    PressKey(*options.PlacesOne());
    REQUIRE(scene.Show());
    CHECK(scene.Values().placesOne && options.PlacesOne()->GetState() == ui::CheckState::Checked);
    CHECK(!options.PaintDensity()->IsEnabled() && options.Placement()->IsEnabled());

    CHECK(options.Placement()->Select(1, ui::SelectionCause::Key) && scene.Values().cyclesTypes);
    FoliageToolValues values = scene.Values();
    values.cyclesTypes = false;
    values.placesOne = false;
    scene.Mode()->SetValues(values);
    REQUIRE(scene.Show() && options.Placement()->SelectedIndex() == 0);

    REQUIRE(scene.PressTool("Single"));
    CHECK(options.PlacesOne()->GetState() == ui::CheckState::Checked);
    PressKey(*options.PlacesOne());
    REQUIRE(scene.Show());
    CHECK(scene.Mode()->Session().Tool() == FoliageToolKind::Paint && !scene.Values().placesOne);
    CHECK(options.BrushSize()->IsEnabled());
}

// 필터는 바로 붓에 듣는다. 바닥 판은 정적 메시가 아닌 시험용 면이므로 지형 상자로만 확인한다.
TEST(FoliageEditor_PanelChangesFilters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    ui::CheckBox& terrain = *scene.Options().TerrainFilter();
    CHECK(terrain.GetState() == ui::CheckState::Checked);
    PressKey(terrain);
    REQUIRE(scene.Show());
    CHECK(!scene.Values().filter.terrain && terrain.GetState() == ui::CheckState::Unchecked);
    CHECK(scene.Values().filter.staticMeshes);
}

// Tryout 동안에는 까닭을 보이고 모두 꺼진다. 읽기 전용 레벨에서는 고르기만 된다.
TEST(FoliageEditor_PanelSaysWhyItIsBlocked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    CHECK(!IsShown(scene.Panel().BlockNotice()));
    scene.block = EditorModeBlock::Tryout;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Show());
    CHECK(IsShown(scene.Panel().BlockNotice()));
    CHECK(scene.Panel().BlockNotice()->Message() ==
          StringView("Foliage cannot be edited during a Tryout"));
    CHECK(!scene.CanPress("Paint") && !scene.CanPress("Select") && !scene.CanPress("All"));
    CHECK(!scene.Options().IsEnabled());

    scene.block = EditorModeBlock::None;
    REQUIRE(scene.level.base.session.Packages().MarkReadOnly(
        FixedId(editor_level_session_test::MainLevelId)));
    scene.modes.RequestUpdate();
    REQUIRE(scene.Show());
    CHECK(IsShown(scene.Panel().BlockNotice()));
    CHECK(!scene.CanPress("Paint") && scene.CanPress("Select") && scene.CanPress("All"));
    CHECK(scene.Options().IsEnabled());
}

// 모드가 끝나면 패널은 꺼진 채 남고, 남은 단추를 눌러도 아무 일이 없다.
TEST(FoliageEditor_PanelOutlivesTheMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.EnterWithBush() && scene.Open());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Panel().IsAttached() && !scene.Panel().IsEnabled());
    CHECK(!scene.CanPress("Paint") && !scene.IsChecked("Paint"));
    (void)scene.Button("Erase").execute.ExecuteIfBound();
    PressKey(*scene.Options().TerrainFilter());
    CHECK(TypeNumber(*scene.Options().BrushSize(), "500") && scene.Show());

    REQUIRE(scene.Enter());
    CHECK(scene.Mode()->Session().Tool() == FoliageToolKind::Paint);
    CHECK(scene.Values().brushSize == ModeBrushSize && scene.Values().filter.terrain);
}

} // namespace rocks::test::foliage_editor_panel_tests_file
#endif
