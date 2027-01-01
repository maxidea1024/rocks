#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellNavigationMenu.h"
#include "ShellNavigationTestSupport.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Build 메뉴의 navigation 항목 시험이다(Docs/Design/Navigation 15.7절): 차례, 켜짐, 누르면 하는 일.
namespace rocks::shell_navigation_menu_tests_file {

using namespace rocks::shell_navigation_test;

namespace {

constexpr usize RowCount = 3;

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
        ui::MenuRow* rows[RowCount] = {};
        usize count = 0;
        for (usize index = 0; index < panel->ChildCount(); ++index) {
            // 묶음의 제목은 줄이 아니다.
            if (auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index))) {
                if (count < RowCount) {
                    rows[count] = row;
                }

                ++count;
            }
        }

        if (count == RowCount) {
            build = rows[0];
            cancel = rows[1];
            update = rows[2];
        }
    }

    SharedPtr<ui::MenuPanel> panel;
    ui::MenuRow* build = nullptr;
    ui::MenuRow* cancel = nullptr;
    ui::MenuRow* update = nullptr;
};

} // namespace

TEST(ShellNavigationMenu_RunsBuildsAndTogglesTheUpdate) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    Allocator& allocator = scene.env.allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE((owner && registry.RegisterMenu(owner.Value(), ShellBuildMenuName)));
    ShellNavigationMenu menu(registry, *scene.build, scene.preferences);
    REQUIRE(menu.Register());
    CHECK(menu.Register().Error() == ErrorCode::AlreadyExists);

    Array<MenuOutlineItem> items(allocator);
    REQUIRE(registry.Outline(ShellBuildMenuName, items));
    const StringView names[] = {ShellBuildNavigationSection, ShellBuildPathsEntry,
                                ShellCancelNavigationEntry, ShellUpdateNavigationEntry};
    REQUIRE(items.Size() == sizeof(names) / sizeof(names[0]));
    for (usize index = 0; index < items.Size(); ++index) {
        CHECK(items[index].name == names[index]);
    }

    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE((anchor && shaper && scene.notices.root->TryAddSlot(anchor.Value(), 0)));
    REQUIRE(scene.notices.app.UpdatePaintCache(
        ui::Geometry::Root(shell_lighting_test::NoticeArea, {}), 1));
    auto context = ui::MenuContext::ForElement(
        allocator, *scene.notices.root, SharedPtr<ui::TextShaper>(shaper.Value()), *anchor.Value());
    REQUIRE(context);
    // 줄의 켜짐은 메뉴를 열 때 정해진다. 누르면 메뉴가 닫히므로 누를 때마다 다시 연다.
    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.build != nullptr);
        CHECK((opened.build->IsEnabled() && !opened.cancel->IsEnabled()));
        CHECK(opened.update->IsChecked());
        opened.build->Invoke();
        CHECK(scene.build->IsBuilding());
    }

    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.build != nullptr);
        CHECK((!opened.build->IsEnabled() && opened.cancel->IsEnabled()));
        opened.cancel->Invoke();
        CHECK(!scene.build->IsBuilding());
        CHECK(scene.navigation->cancels == 1u);
    }

    {
        OpenedMenu opened(registry, context.Value(), *anchor.Value());
        REQUIRE(opened.update != nullptr);
        opened.update->Invoke();
        CHECK(!scene.preferences.UpdatesAutomatically());
    }

    OpenedMenu opened(registry, context.Value(), *anchor.Value());
    REQUIRE(opened.update != nullptr);
    CHECK((!opened.update->IsChecked() && opened.build->IsEnabled()));
}

} // namespace rocks::shell_navigation_menu_tests_file

#endif
