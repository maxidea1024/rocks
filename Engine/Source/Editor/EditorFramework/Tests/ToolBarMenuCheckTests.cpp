#include "../../../Runtime/UiFramework/Tests/BasicsBench.h"

#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ToolBarMenuCheck.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>

// self-test가 툴바 콤보의 메뉴를 여는 도우미의 시험이다(Docs/Design/RocksStrata 16.15절): 보이는
// 콤보는 바로, 넘침 메뉴로 들어간 콤보는 넘침 메뉴로 연다.
namespace tool_bar_menu_check_tests_file {

using namespace rocks;
using editor::PanelSelfCheckContext;
using editor::PanelSelfCheckDrawFrames;
using editor::ToolBarMenuCheck;

namespace {

constexpr usize ComboCount = 6;
// 콤보 몇은 보이고 둘 이상은 넘치는 창이다.
constexpr Vec2 Window{180.0f, 200.0f};

// 콤보 여섯이 다 들지 않는 툴바다. index 콤보의 메뉴에는 항목이 index + 1개 있다.
struct OverflowScene {
    ui::BasicsBench bench;
    SharedPtr<ui::ToolBar> toolBar;
    PanelSelfCheckContext context;

    // skipped 콤보는 넘쳐도 넘침 메뉴에 들지 않는다.
    bool Make(const Text& label, usize skipped = ComboCount) noexcept {
        bench.shaper = ui::MakeShaper(bench.allocator);
        ui::ToolBarBuilder builder(bench.allocator, bench.shaper, {}, ui::ToolBarKind::Slim);
        for (usize index = 0; index < ComboCount; ++index) {
            builder.SetBlockResize({.appearsInOverflow = index != skipped});
            builder.AddIconComboButton(
                label.Clone(), ui::icons::Plus,
                ui::MenuFill::CreateLambda([index](ui::MenuBuilder& menu) noexcept {
                    for (usize item = 0; item <= index; ++item) {
                        menu.AddEntry(Text(Invariant("Item")), {});
                    }

                    return Result<void>::Success();
                }),
                Text(Invariant("Tip")));
        }

        auto made = builder.MakeToolBar();
        if (!made) {
            return false;
        }

        toolBar = made.Value();
        context.drawFrames =
            PanelSelfCheckDrawFrames::CreateLambda([this]() noexcept { return Frame(); });
        return bench.Make(toolBar) && Frame() && toolBar->IsOverflowing();
    }

    bool Frame() noexcept {
        bench.app.BeginFrame();
        return bench.app.UpdatePaintCache(ui::Geometry::Root(Window, {}), 1).IsOk();
    }

    ToolBarMenuCheck::FindCombo Finder(usize index) noexcept {
        return ToolBarMenuCheck::FindCombo::CreateLambda([this, index]() noexcept {
            return ui::ElementCast<ui::ToolBarComboButton>(toolBar->BlockElement(index));
        });
    }
};

} // namespace

TEST(ToolBarMenuCheck_OpensShownAndOverflowedCombos) {
    OverflowScene scene;
    REQUIRE(scene.Make(Text(Invariant("Show"))));
    usize clipped = 0;
    for (usize index = 0; index < ComboCount; ++index) {
        const bool isClipped = scene.toolBar->IsBlockClipped(index);
        clipped += isClipped ? 1 : 0;
        ToolBarMenuCheck menu(scene.context, scene.Finder(index));
        CHECK(menu.Content() == nullptr);
        REQUIRE(menu.Open());
        CHECK(scene.toolBar->OverflowButton()->IsOpen() == isClipped);
        // 이웃 콤보의 메뉴가 아니라 이 콤보의 메뉴다.
        ui::Element* const content = menu.Content();
        REQUIRE(content != nullptr);
        const auto* const panel = ui::ElementCast<ui::MenuPanel>(content);
        REQUIRE(panel != nullptr);
        CHECK(panel->ChildCount() == index + 1);
        menu.Close();
        CHECK(menu.Content() == nullptr && !scene.toolBar->OverflowButton()->IsOpen());
    }

    // 보이는 콤보와 넘친 콤보(둘 이상)를 모두 보았다.
    CHECK(clipped > 1);
    CHECK(clipped < ComboCount);
}

// 넘침 메뉴에 들지 않는 콤보는 줄을 차지하지 않는다. 그 뒤의 콤보도 자기 메뉴를 연다.
TEST(ToolBarMenuCheck_SkipsCombosLeftOutOfOverflow) {
    OverflowScene scene;
    REQUIRE(scene.Make(Text(Invariant("Show")), ComboCount - 2));
    REQUIRE(scene.toolBar->IsBlockClipped(ComboCount - 2));
    REQUIRE(scene.toolBar->IsBlockClipped(ComboCount - 1));
    ToolBarMenuCheck menu(scene.context, scene.Finder(ComboCount - 1));
    REQUIRE(menu.Open());
    const auto* const panel = ui::ElementCast<ui::MenuPanel>(menu.Content());
    REQUIRE(panel != nullptr);
    CHECK(panel->ChildCount() == ComboCount);
}

// 넘침 메뉴의 줄에 이름이 없으면 사람이 고를 수 없다. 검사는 실패하고 메뉴를 닫는다.
TEST(ToolBarMenuCheck_RejectsNamelessOverflowRow) {
    OverflowScene scene;
    REQUIRE(scene.Make(Text(Invariant(" "))));
    REQUIRE(scene.toolBar->IsBlockClipped(ComboCount - 1));
    {
        ToolBarMenuCheck menu(scene.context, scene.Finder(ComboCount - 1));
        CHECK(!menu.Open());
    }

    CHECK(!scene.toolBar->OverflowButton()->IsOpen());
}

TEST(ToolBarMenuCheck_FailsWithoutCombo) {
    OverflowScene scene;
    REQUIRE(scene.Make(Text(Invariant("Show"))));
    ToolBarMenuCheck menu(scene.context, scene.Finder(ComboCount));
    CHECK(!menu.Open() && menu.Content() == nullptr);
}

} // namespace tool_bar_menu_check_tests_file
