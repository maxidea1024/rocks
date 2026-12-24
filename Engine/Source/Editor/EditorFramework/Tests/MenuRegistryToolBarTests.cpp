#include "ShellNotificationTestSupport.h"

#include <EditorFramework/Menus/MenuRegistry.h>

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Text/TextShaper.h>

// 등록부의 툴바 채우기 시험이다(Docs/Design/RocksStrata 44.4.1 1): SubMenu 항목은 글이 보이는
// 콤보이고, settingsCombo를 주면 앞 단추의 선택지 콤보다. SubMenu가 아닌 항목에는 줄 수 없다.
namespace menu_registry_tool_bar_tests_file {

using namespace rocks;
using editor::MenuEntryKind;
using editor::MenuFillContext;
using editor::MenuKind;
using editor::MenuRegistry;

TEST(MenuRegistry_ToolBarSettingsCombo) {
    constexpr StringView bar = "Test.SettingsBar";
    constexpr StringView options = "Test.SettingsBar.Options";
    SystemAllocator allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(registry.RegisterMenu(owner.Value(), bar, {.kind = MenuKind::ToolBar}));
    REQUIRE(registry.RegisterMenu(owner.Value(), options));
    bool enabled = false;
    REQUIRE(registry.AddEntry(
        owner.Value(), bar, "Main",
        {.kind = MenuEntryKind::Action,
         .name = "Run",
         .label = Text(Invariant("Run")),
         .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}}));
    REQUIRE(registry.AddEntry(owner.Value(), bar, "Main",
                              {.kind = MenuEntryKind::SubMenu,
                               .name = "RunOptions",
                               .label = Text(Invariant("Run Options")),
                               .action = {.canExecute = Delegate<bool()>::CreateLambda(
                                              [&enabled]() noexcept { return enabled; }),
                                          .toolTip = Invariant("Choose how to run")},
                               .subMenu = options,
                               .settingsCombo = true}));
    REQUIRE(registry.AddEntry(owner.Value(), bar, "Main",
                              {.kind = MenuEntryKind::SubMenu,
                               .name = "View",
                               .label = Text(Invariant("View")),
                               .subMenu = options}));

    auto shaper =
        SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    ui::ToolBarBuilder builder(allocator, SharedPtr<ui::TextShaper>(shaper.Value()), {},
                               ui::ToolBarKind::Slim);
    const MenuFillContext context;
    REQUIRE(registry.FillToolBar(bar, builder, context));
    auto made = builder.MakeToolBar();
    REQUIRE(made && made.Value()->BlockCount() == 3);
    const ui::ToolBarBlock* combo = made.Value()->BlockAt(1);
    REQUIRE(combo != nullptr);
    CHECK(combo->kind == ui::ToolBarBlockKind::ComboButton && combo->settings);
    CHECK(combo->label.SourcePattern() == "Run Options" &&
          combo->toolTip.SourcePattern() == "Choose how to run");
    REQUIRE(combo->canExecute.IsBound());
    CHECK(!combo->canExecute.Execute());
    enabled = true;
    CHECK(combo->canExecute.Execute());
    const ui::ToolBarBlock* view = made.Value()->BlockAt(2);
    REQUIRE(view != nullptr);
    CHECK(view->kind == ui::ToolBarBlockKind::ComboButton && !view->settings);

    // SubMenu가 아닌 항목은 거절한다.
    auto refused =
        registry.AddEntry(owner.Value(), bar, "Main",
                          {.kind = MenuEntryKind::Action,
                           .name = "Wrong",
                           .label = Text(Invariant("Wrong")),
                           .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})},
                           .settingsCombo = true});
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
}

} // namespace menu_registry_tool_bar_tests_file
