// Resize 도구와 패널의 시험이다(Docs/Design/Terrain 8.9.8절 TN7g1 — 에디터 데이터 빌드): 새 값의
// 처음 값과 되돌리는 때, 적용과 undo와 대상, 바꿀 수 없는 때, viewport의 누름, 패널의 줄과 단추와
// 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/Mode/TerrainEditText.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::resize_mode_tests_file {

using namespace panel_support;

namespace {

// 시험 지형은 7 quad section 하나짜리 component 3×2다. 15 quad로 넓히면 2×1이다.
constexpr int32 ResizeTestQuads = 7;
constexpr int32 ResizeTestNextQuads = 15;

struct ResizeScene : PanelScene {
    using PanelScene::PanelScene;

    bool StartResize(AssetEnv& env) noexcept {
        return Start(env) && Settle() && Mode()->SetTool(TerrainToolKind::Resize) && Settle();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    TransactionHistory& Settings() noexcept {
        return Mode()->Settings().History();
    }

    TerrainResize Wanted() noexcept {
        TerrainResize resize;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { resize = settings.Resize(); });
        return resize;
    }

    bool SetSections(int32 quads, int32 sections) noexcept {
        return Mode()->Settings().SetResizeSections(quads, sections, "Test").IsOk();
    }

    // 대상 지형이 section 한 변 quad 수와 component 수가 이것인지다.
    bool IsTarget(int32 quads, IntVec2 count) noexcept {
        const Optional<TerrainSizing> now = Mode()->CurrentSizing();
        return now && now->subsectionSizeQuads == quads && now->componentCountX == count.x &&
               now->componentCountY == count.y;
    }
};

} // namespace

// 새 값은 도구를 켤 때와 대상이 바뀔 때 지금 값에서 시작하고, undo에 남지 않는다.
TEST(TerrainResizeMode_StartsAtCurrentSize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ResizeScene scene(env);
    REQUIRE(scene.StartResize(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(scene.IsTarget(ResizeTestQuads, IntVec2(3, 2)));
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestQuads);
    CHECK(scene.Wanted().numSubsections == 1 && scene.Settings().UndoCount() == 0);
    CHECK(mode.ResizeRefusal() == TerrainResizeRefusal::SameSize && !mode.CanApplyResize());

    REQUIRE(scene.SetSections(ResizeTestNextQuads, 2));
    CHECK(scene.Settings().UndoCount() == 1 && mode.CanApplyResize());
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && mode.SetTool(TerrainToolKind::Resize));
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestQuads);
    CHECK(scene.Wanted().numSubsections == 1 && scene.Settings().UndoCount() == 1);

    // 다른 지형으로 옮겨도 되돌아간다.
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Settle());
    REQUIRE(scene.SetSections(ResizeTestNextQuads, 1));
    REQUIRE(mode.SetTerrain(second));
    CHECK(mode.Tool() == TerrainToolKind::Resize);
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestQuads);
}

// 적용은 레벨의 undo 하나고 새 지형이 대상이 된다. 되돌리면 옛 지형이 다시 대상이 된다.
TEST(TerrainResizeMode_ApplyAndUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ResizeScene scene(env);
    REQUIRE(scene.StartResize(env));
    // 목록의 처음이 아닌 지형으로 시험한다. 되돌린 뒤에 다른 지형이 대상이 되면 안 된다.
    REQUIRE(!(scene.tools.AddTerrain() == Guid{}) && scene.Settle());
    TerrainEditMode& mode = *scene.Mode();
    const TerrainWorldSubsystem& subsystem = scene.tools.setup.Subsystem();
    REQUIRE(subsystem.InfoCount() == 2);
    const Guid old = subsystem.InfoAt(1).TerrainGuid();
    REQUIRE(mode.SetTerrain(old) && scene.Settle());

    // 크기가 같으면 아무 일도 없다.
    const usize undo = scene.Level().UndoCount();
    mode.ApplyResize();
    CHECK(scene.Level().UndoCount() == undo && mode.TerrainGuid() == old);

    REQUIRE(scene.SetSections(ResizeTestNextQuads, 1));
    mode.ApplyResize();
    CHECK(!mode.HasResizeFailed() && mode.Tool() == TerrainToolKind::Resize);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Changing Terrain Component Size"));
    const Guid resized = mode.TerrainGuid();
    CHECK(!(resized == old) && subsystem.InfoCount() == 2 && subsystem.FindInfo(old) == nullptr);
    CHECK(scene.IsTarget(ResizeTestNextQuads, IntVec2(2, 1)));
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestNextQuads && !mode.CanApplyResize());
    const TerrainInfo* info = subsystem.FindInfo(resized);
    REQUIRE(info != nullptr);
    CHECK(scene.tools.setup.level.levels->Document()->Selection().Contains(info->Owner()));
    REQUIRE(scene.Settle());
    CHECK(mode.TerrainGuid() == resized);

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(mode.TerrainGuid() == old && mode.Tool() == TerrainToolKind::Resize);
    CHECK(scene.IsTarget(ResizeTestQuads, IntVec2(3, 2)));
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestQuads);
    CHECK(subsystem.InfoCount() == 2);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(mode.TerrainGuid() == resized);
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestNextQuads);
    CHECK(scene.blocks.IsEmpty());
}

// 편집할 수 없거나 도구 설정의 끌기가 열려 있으면 바꾸지 않는다.
TEST(TerrainResizeMode_Blocked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ResizeScene scene(env);
    REQUIRE(scene.StartResize(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.SetSections(ResizeTestNextQuads, 1) && mode.CanApplyResize());
    const Guid old = mode.TerrainGuid();
    {
        editor::TransactionScope drag(scene.Settings(), "Drag");
        CHECK(!mode.CanApplyResize());
        mode.ApplyResize();
        CHECK(mode.TerrainGuid() == old);
        CHECK(drag.Cancel());
    }

    scene.block = EditorModeBlock::Tryout;
    CHECK(!mode.CanApplyResize());
    mode.ApplyResize();
    CHECK(mode.TerrainGuid() == old);
    scene.block = EditorModeBlock::None;
    CHECK(mode.CanApplyResize());

    // 다른 편집이 레벨의 Transaction을 열어 두었으면 실패를 알린다.
    {
        editor::TransactionScope other(scene.Level(), "Other");
        mode.ApplyResize();
        CHECK(mode.TerrainGuid() == old && mode.HasResizeFailed());
        CHECK(other.Cancel());
    }

    REQUIRE(scene.Settle());
    CHECK(mode.TerrainGuid() == old);
    mode.ApplyResize();
    CHECK(!(mode.TerrainGuid() == old) && !mode.HasResizeFailed());

    // 실패한 뒤 대상이 바뀌면(undo로 옛 지형이 돌아온다) 실패를 잊는다.
    REQUIRE(scene.Settle() && scene.SetSections(ResizeTestQuads, 1) && mode.CanApplyResize());
    {
        editor::TransactionScope other(scene.Level(), "Other");
        mode.ApplyResize();
        CHECK(mode.HasResizeFailed());
        CHECK(other.Cancel());
    }

    REQUIRE(scene.Settle() && mode.HasResizeFailed());
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(mode.TerrainGuid() == old && !mode.HasResizeFailed());

    // 다른 도구에서는 듣지 않는다.
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    CHECK(!mode.CanApplyResize());
}

// viewport의 누름은 선택으로 넘어가고, 그리는 것이 없다.
TEST(TerrainResizeMode_LeavesViewport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ResizeScene scene(env);
    REQUIRE(scene.StartResize(env));
    scene.Hover(Optional<EditorViewportPointer>(scene.At(IntVec2(1, 1))));
    CHECK(!scene.Press(scene.At(IntVec2(1, 1))));
    CHECK(scene.Mode()->SelectedComponentCount() == 0);
    CHECK(scene.Mode()->GizmoTarget() == nullptr);
    editor::SceneViewElements elements(env.allocator);
    REQUIRE(scene.Mode()->AppendElements(*scene.view, elements));
    CHECK(elements.IsEmpty());
}

// 패널은 지금 값과 새 값을 나란히 보이고, 단추가 적용한다.
TEST(TerrainResizeMode_PanelRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ResizeScene scene(env);
    REQUIRE(scene.StartResize(env) && scene.MakePanel() && scene.Update());
    CHECK(scene.CategoryName(0) == "Change Component Size");
    CHECK(scene.HasRows({{"ResizeHeader", "ResizeSectionSize", "ResizeSectionsPerComponent",
                          "ResizeRegionGridSize", "resizeMode", "ResizeNumberOfComponents",
                          "ResizeOverallResolution", "ResizeTotalComponents", "ResizeApply"}}));

    const SharedPtr<ui::Element> header = scene.MakeCell("ResizeHeader");
    const SharedPtr<ui::Element> sizeCell = scene.MakeCell("ResizeSectionSize");
    const SharedPtr<ui::Element> sectionsCell = scene.MakeCell("ResizeSectionsPerComponent");
    const SharedPtr<ui::Element> countCell = scene.MakeCell("ResizeNumberOfComponents");
    const SharedPtr<ui::Element> resolutionCell = scene.MakeCell("ResizeOverallResolution");
    const SharedPtr<ui::Element> totalCell = scene.MakeCell("ResizeTotalComponents");
    const SharedPtr<ui::Element> applyCell = scene.MakeCell("ResizeApply");
    const auto shows = [](const SharedPtr<ui::Element>& cell, usize index,
                          StringView expected) noexcept {
        auto* label = Part<ui::TextLabel>(cell, index);
        return label != nullptr && PanelShowsAs(label->BoundText(), expected);
    };
    CHECK(shows(header, 0, "Original") && shows(header, 1, "New"));
    CHECK(shows(sizeCell, 0, "7\u00D77 Quads") && shows(sectionsCell, 0, "1\u00D71 Section"));
    CHECK(shows(countCell, 0, "3\u00D72") && shows(countCell, 1, "3\u00D72"));
    CHECK(shows(resolutionCell, 0, "22\u00D715") && shows(totalCell, 0, "6"));
    auto* size = Part<ui::TextComboBox>(sizeCell);
    auto* sections = Part<ui::TextComboBox>(sectionsCell);
    auto* apply = Part<ui::Button>(applyCell);
    auto* notice = Part<ui::NoticeBox>(applyCell);
    REQUIRE(size != nullptr && sections != nullptr && apply != nullptr && notice != nullptr);
    CHECK(size->SelectedIndex() == 0 && sections->SelectedIndex() == 0);
    // 크기가 같은 것은 알리지 않는다.
    CHECK(!apply->IsEnabled() && notice->GetVisibility() == ui::Visibility::Collapsed);

    REQUIRE(size->Select(1, ui::SelectionCause::Pointer) && scene.Update());
    CHECK(scene.Wanted().subsectionSizeQuads == ResizeTestNextQuads && scene.SettingsUndo() == 1);
    CHECK(shows(countCell, 0, "3\u00D72") && shows(countCell, 1, "2\u00D71"));
    CHECK(shows(resolutionCell, 1, "31\u00D716") && shows(totalCell, 1, "2"));
    CHECK(apply->IsEnabled());
    REQUIRE(sections->Select(1, ui::SelectionCause::Pointer) && scene.Update());
    CHECK(scene.Wanted().numSubsections == 2 && scene.SettingsUndo() == 2);
    CHECK(shows(countCell, 1, "1\u00D71"));

    PressElement(*apply);
    REQUIRE(scene.Update());
    CHECK(scene.IsTarget(ResizeTestNextQuads, IntVec2(1, 1)));
    CHECK(shows(sizeCell, 0, "15\u00D715 Quads") && shows(countCell, 0, "1\u00D71"));
    CHECK(size->SelectedIndex() == 1 && sections->SelectedIndex() == 1 && !apply->IsEnabled());

    // 실패하면 까닭이 보이고, 도구를 바꾸면 사라진다.
    REQUIRE(size->Select(0, ui::SelectionCause::Pointer) && scene.Update());
    {
        editor::TransactionScope other(scene.Level(), "Other");
        PressElement(*apply);
        CHECK(other.Cancel());
    }

    REQUIRE(scene.Update());
    CHECK(notice->GetVisibility() == ui::Visibility::Visible);
    CHECK(notice->Kind() == ui::NoticeKind::Error);
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select));
    CHECK(!scene.Mode()->HasResizeFailed());
}

// 까닭마다 글이 있고, 바꾼 것이 없을 뿐이면 글이 없다.
TEST(TerrainResizeMode_RefusalTexts) {
    for (const TerrainResizeRefusal refusal :
         {TerrainResizeRefusal::Empty, TerrainResizeRefusal::InvalidGrid,
          TerrainResizeRefusal::InvalidSize, TerrainResizeRefusal::TooLarge,
          TerrainResizeRefusal::NothingLeft, TerrainResizeRefusal::BrushesUpdating}) {
        CHECK(!TerrainResizeRefusalText(refusal).IsEmpty());
    }

    CHECK(TerrainResizeRefusalText(TerrainResizeRefusal::None).IsEmpty());
    CHECK(TerrainResizeRefusalText(TerrainResizeRefusal::SameSize).IsEmpty());
    CHECK(!TerrainResizeFailedText().IsEmpty());
}

} // namespace rocks::test::terrain_editor::resize_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
