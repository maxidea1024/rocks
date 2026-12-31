#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewMenus.h"
#include "AnimationGraphMenusTestBench.h"
#include "AnimationGraphPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>

// 그래프 창의 미리 보기 메뉴다(Docs/Design/AnimationGraph 23.6절): 툴바의 메시 콤보, viewport의
// LOD 콤보, 재생 줄의 빠르기 콤보, Show 메뉴의 Animation.
namespace animation_graph_preview_menus_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using namespace rocks::editor::inspector_rows_test_support;
using Command = AnimationPreviewCommand;

using MenusBench = GraphMenusBench<GraphPreviewBench>;

} // namespace

TEST(EditorAnimation_GraphPreviewMeshCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost());
    SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* combo = ComboNamed(*bar, "Ant");
    REQUIRE(combo != nullptr && combo->canExecute.IsBound() && combo->canExecute.Execute());

    // 스켈레톤이 같은 메시만 보이고, 고르면 바로 바뀐다.
    const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu && bench.picked.filter.IsBound() && bench.picked.onSelected.IsBound());
    CHECK(bench.picked.filter.Execute(FixedId(BearId)));
    CHECK(!bench.picked.filter.Execute(FixedId(HorseId)));
    CHECK(!bench.picked.filter.Execute(FixedId(MissingMeshId)));
    const AssetId bear = FixedId(BearId);
    bench.picked.onSelected.Execute(Span<const AssetId>(&bear, 1));
    REQUIRE(bench.Settle());
    CHECK(bench.Preview().Panel()->Meshes().Shown() == bear);
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "bear") != nullptr && ComboNamed(*bar, "Ant") == nullptr);

    // 메뉴가 연 채 창을 닫아도 고르기는 무동작이다. 내용을 놓은 창에는 묶음이 없다.
    bench.CloseContent();
    bench.picked.onSelected.Execute(Span<const AssetId>(&bear, 1));
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "bear") == nullptr);
}

// 보일 메시가 없으면 고를 것이 없고 콤보의 글은 하는 일의 이름이다.
TEST(EditorAnimation_GraphPreviewMeshComboWithoutMeshes) {
    MenusBench bench;
    REQUIRE(bench.ready && bench.OpenMembers() && bench.Watch() && bench.RegisterHost());
    const SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* const combo = ComboNamed(*bar, "Preview Mesh");
    REQUIRE(combo != nullptr && combo->canExecute.IsBound());
    CHECK(!combo->canExecute.Execute());
}

// 실행 상태를 보일 대상이다. 콤보의 글이 지금 고른 것이다.
TEST(EditorAnimation_GraphDebugTargetCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost());
    SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* const combo = ComboNamed(*bar, "Preview");
    REQUIRE(combo != nullptr);
    const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu);
    ui::MenuRow* const preview = RowOf(menu, "Preview");
    ui::MenuRow* const none = RowOf(menu, "None");
    REQUIRE(preview != nullptr && none != nullptr);
    CHECK(preview->IsChecked() && !none->IsChecked());
    none->Invoke();
    CHECK(!preview->IsChecked() && none->IsChecked());
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "No Debug Target") != nullptr &&
          ComboNamed(*bar, "Preview") == nullptr);

    // 내용을 놓은 창에는 없다.
    bench.CloseContent();
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "No Debug Target") == nullptr);
}

TEST(EditorAnimation_GraphPreviewLodCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost() && bench.LoadMesh());
    SharedPtr<ui::ToolBar> bar = bench.ViewportBar(&bench.Viewport());
    REQUIRE(bar);
    const ui::ToolBarBlock* combo = ComboNamed(*bar, "LOD Auto");
    REQUIRE(combo != nullptr);
    {
        const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
        REQUIRE(menu);
        ui::MenuRow* const automatic = RowOf(menu, "LOD Auto");
        ui::MenuRow* const second = RowOf(menu, "LOD 1");
        REQUIRE(automatic != nullptr && second != nullptr);
        // 시험 메시의 LOD는 둘이다.
        CHECK(RowOf(menu, "LOD 0") != nullptr && RowOf(menu, "LOD 2") == nullptr);
        CHECK(automatic->IsChecked() && !second->IsChecked());
        second->Invoke();
        CHECK(bench.Shown().Lod() == 1 && second->IsChecked() && !automatic->IsChecked());
    }

    bar = bench.ViewportBar(&bench.Viewport());
    CHECK(bar && ComboNamed(*bar, "LOD 1") != nullptr);
    // 다른 편집기의 viewport에는 없다.
    bar = bench.ViewportBar(nullptr);
    CHECK(bar && ComboOf(*bar, 0) == nullptr);
}

TEST(EditorAnimation_GraphPreviewSpeedCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview());
    ui::ComboButton* const combo = bench.Preview().Transport()->SpeedCombo();
    REQUIRE(combo != nullptr && combo->IsEnabled() && HasText(combo, "x1.0"));
    REQUIRE(combo->Open() && bench.Frame());
    ui::MenuRow* const half = BlendWindowBench::FindRow(combo->MenuContent(), "x0.5");
    REQUIRE(half != nullptr &&
            BlendWindowBench::FindRow(combo->MenuContent(), "xCustom") != nullptr);
    half->Invoke();
    REQUIRE(bench.Frame());
    CHECK(bench.Preview().Speed().Choice() == AnimationPreviewSpeedChoice::Half);
    CHECK(HasText(combo, "x0.5"));

    // Custom Speed 칸에 넣으면 Custom이 된다.
    if (!combo->IsOpen()) {
        REQUIRE(combo->Open() && bench.Frame());
    }

    ui::SpinBox* const spin = Part<ui::SpinBox>(combo->MenuContent());
    REQUIRE(spin != nullptr &&
            spin->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 2.5}));
    REQUIRE(bench.Frame());
    CHECK(bench.Preview().Speed().Choice() == AnimationPreviewSpeedChoice::Custom &&
          bench.Preview().Speed().Value() == 2.5);
    CHECK(HasText(combo, "x2.5"));

    // 값이 같아도 Custom은 소수 한 자리다.
    bench.Preview().ChooseSpeed(AnimationPreviewSpeedChoice::Quarter);
    REQUIRE(bench.Frame());
    CHECK(HasText(combo, "x0.25"));
    REQUIRE(bench.Preview().SetCustomSpeed(0.25) && bench.Frame());
    CHECK(!HasText(combo, "x0.25"));

    // 메뉴가 열린 채 창을 닫는다. 콤보는 재생 줄이 쥔다.
    if (!combo->IsOpen()) {
        REQUIRE(combo->Open() && bench.Frame());
    }

    const SharedPtr<ui::Element> transport = bench.Preview().Transport()->Element();
    bench.CloseContent();
    CHECK(!combo->IsOpen());
}

TEST(EditorAnimation_GraphPreviewRootMotionCommands) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview());
    const SharedPtr<ui::Element> menu =
        bench.MakeMenu(ui::MenuFill::CreateLambda([&bench](ui::MenuBuilder& builder) noexcept {
            AddAnimationShowMenu(builder, bench.content.commands, AnimationGraphEditorCommandDomain,
                                 AnimationPreviewKind::Live);
            return Result<void>::Success();
        }));
    CHECK(menu && RowOf(menu, "Animation") != nullptr);

    const ui::CommandList& commands = *bench.content.commands;
    const Guid ignore = GraphPreviewBench::CommandId(Command::RootMotionIgnore);
    const Guid loop = GraphPreviewBench::CommandId(Command::RootMotionLoop);
    REQUIRE(bench.Run(Command::RootMotionIgnore));
    CHECK(commands.IsChecked(ignore) && !commands.IsChecked(loop));
    CHECK(bench.Shown().RootMotion() == AnimationPreviewRootMotion::Ignore);
    REQUIRE(bench.Run(Command::RootMotionLoop));
    CHECK(!commands.IsChecked(ignore) && commands.IsChecked(loop));
    CHECK(bench.Shown().RootMotion() == AnimationPreviewRootMotion::Loop);
}

} // namespace animation_graph_preview_menus_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
