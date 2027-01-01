#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellLightingMenu.h"
#include "ShellLightingTestSupport.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Build 메뉴의 조명 항목 시험이다(Docs/Design/Ignis 14.16.7·14.20.8절): 차례와, 미리보기 체크
// 항목이 설정을 바꾸는 것.
namespace shell_lighting_menu_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;

constexpr usize NameCount = 7;

// 연 Build 메뉴다. 만들지 못했거나 줄 수가 다르면 줄이 null이다.
struct OpenedMenu {
    OpenedMenu(MenuRegistry& registry, const SharedPtr<ui::MenuContext>& context,
               ui::MenuAnchor& anchor) noexcept {
        ui::MenuBuilder builder(context, &anchor);
        if (!registry.Fill(ShellBuildMenuName, builder, MenuFillContext())) {
            return;
        }

        auto made = builder.MakePanel();
        if (!made) {
            return;
        }

        panel = Move(made.Value());
        // 묶음의 제목은 줄이 아니다.
        constexpr usize RowCount = NameCount - 1;
        ui::MenuRow* rows[RowCount] = {};
        usize count = 0;
        for (usize index = 0; index < panel->ChildCount(); ++index) {
            if (auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index))) {
                if (count < RowCount) {
                    rows[count] = row;
                }

                ++count;
            }
        }

        if (count == RowCount) {
            preview = rows[2];
            follow = rows[3];
            bars = rows[4];
        }
    }

    SharedPtr<ui::MenuPanel> panel;
    ui::MenuRow* preview = nullptr;
    ui::MenuRow* follow = nullptr;
    ui::MenuRow* bars = nullptr;
};

TEST(ShellLightingMenu_ChecksFollowSettings) {
    LightingScene scene("shell-lighting-menu", "shell-lighting-menu-engine");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE((owner && registry.RegisterMenu(owner.Value(), ShellBuildMenuName)));
    ShellLightingMenu menu(registry, *scene.bake, scene.preferences);
    REQUIRE(menu.Register());

    Array<MenuOutlineItem> items(allocator);
    REQUIRE(registry.Outline(ShellBuildMenuName, items));
    const StringView names[NameCount] = {ShellBuildLightingSection, ShellBuildLightingEntry,
                                         ShellLightingQualityEntry, ShellPreviewLightingEntry,
                                         ShellFollowEditsEntry,     ShellLightingBarsEntry,
                                         ShellCancelLightingEntry};
    REQUIRE(items.Size() == NameCount);
    for (usize index = 0; index < NameCount; ++index) {
        CHECK(items[index].name == names[index]);
    }

    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE((anchor && shaper && scene.notices.root->TryAddSlot(anchor.Value(), 0)));
    REQUIRE(scene.notices.app.UpdatePaintCache(ui::Geometry::Root(NoticeArea, {}), 1));
    auto context = ui::MenuContext::ForElement(
        allocator, *scene.notices.root, SharedPtr<ui::TextShaper>(shaper.Value()), *anchor.Value());
    REQUIRE(context);
    // 줄의 켜짐은 메뉴를 열 때 정해진다. 누르면 메뉴가 닫히므로 누를 때마다 다시 연다.
    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.preview != nullptr);
        CHECK((opened.preview->IsChecked() && opened.bars->IsChecked()));
        CHECK(opened.bars->IsEnabled());
        opened.bars->Invoke();
        CHECK((!scene.preferences.ShowsProgressBars() && scene.preferences.ShowsPreview()));
        CHECK(!scene.preferences.FollowsEdits());
    }

    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.follow != nullptr);
        CHECK((!opened.follow->IsChecked() && opened.follow->IsEnabled()));
        opened.follow->Invoke();
        CHECK((scene.preferences.FollowsEdits() && !scene.preferences.ShowsProgressBars()));
    }

    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.preview != nullptr);
        CHECK((opened.preview->IsChecked() && !opened.bars->IsChecked()));
        opened.preview->Invoke();
        CHECK(!scene.preferences.ShowsPreview());
    }

    {
        // 미리보기가 꺼져 있으면 막대와 따라가기는 뜻이 없다. 고른 값은 남는다.
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.preview != nullptr);
        CHECK((!opened.preview->IsChecked() && !opened.bars->IsEnabled()));
        CHECK((opened.follow->IsChecked() && !opened.follow->IsEnabled()));
        opened.preview->Invoke();
        CHECK(scene.preferences.ShowsPreview());
    }

    OpenedMenu opened(registry, context.Value(), *anchor.Value());
    REQUIRE(opened.preview != nullptr);
    CHECK((opened.preview->IsChecked() && opened.bars->IsEnabled()));
    CHECK(scene.preferences.Quality() == LightBakeQuality::Preview);
}

} // namespace shell_lighting_menu_tests_file

#endif
