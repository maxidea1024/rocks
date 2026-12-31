#include "ShellNotificationTestSupport.h"

#include <EditorFramework/Menus/MenuRegistry.h>

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 등록부의 위젯 채우기 시험이다(Docs/Design/RocksStrata 44.4.1 1): SubMenu 항목은 글이 보이는
// 콤보이고, settingsCombo를 주면 앞 단추의 선택지 콤보다. SubMenu가 아닌 항목에는 줄 수 없다.
// 메뉴 줄은 항목의 describe로 지금 상태를 말한다.
namespace menu_registry_tool_bar_tests_file {

using namespace rocks;
using editor::MenuEntryKind;
using editor::MenuFillContext;
using editor::MenuKind;
using editor::MenuRegistry;

namespace {

constexpr Vec2 RegistryMenuArea{800.0f, 600.0f};

// element 아래 첫 글 레이블의 글이다(없으면 빈 view).
StringView FirstLabelText(ui::Element& element) noexcept {
    if (const auto* label = ui::ElementCast<ui::TextLabel>(&element)) {
        return label->GetText();
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        ui::Element* child = element.ChildAt(index);
        const StringView found = child != nullptr ? FirstLabelText(*child) : StringView();
        if (!found.IsEmpty()) {
            return found;
        }
    }

    return StringView();
}

} // namespace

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

// 채우기 문맥에 넣는 시험 객체다.
struct ShownKind {
    static constexpr StringView MenuContextName = "ShownKind";

    bool special = false;
};

// 항목은 채울 때마다 이 문맥에 보일지 묻는다.
TEST(MenuRegistry_EntriesAreShownByContext) {
    constexpr StringView bar = "Test.ShownBar";
    SystemAllocator allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(registry.RegisterMenu(owner.Value(), bar, {.kind = MenuKind::ToolBar}));

    const auto add = [&](StringView name, Delegate<bool(const MenuFillContext&)> isShown) noexcept {
        return registry
            .AddEntry(owner.Value(), bar, "Main",
                      {.kind = MenuEntryKind::Action,
                       .name = name,
                       .label = Text::FromValue(name),
                       .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})},
                       .isShown = Move(isShown)})
            .IsOk();
    };
    REQUIRE(add("Always", {}));
    REQUIRE(add("Special", Delegate<bool(const MenuFillContext&)>::CreateLambda(
                               [](const MenuFillContext& context) noexcept {
                                   const ShownKind* kind = context.Find<ShownKind>();
                                   return kind != nullptr && kind->special;
                               })));
    auto shaper =
        SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const auto count = [&](const MenuFillContext& context) noexcept -> usize {
        ui::ToolBarBuilder builder(allocator, SharedPtr<ui::TextShaper>(shaper.Value()), {},
                                   ui::ToolBarKind::Slim);
        if (!registry.FillToolBar(bar, builder, context)) {
            return 0;
        }

        auto made = builder.MakeToolBar();
        return made ? made.Value()->BlockCount() : 0;
    };
    ShownKind kind;
    MenuFillContext context;
    CHECK(count(context) == 1);
    REQUIRE(context.Add(kind));
    CHECK(count(context) == 1);
    kind.special = true;
    CHECK(count(context) == 2);
}

// 상태에 묶인 배지는 등록부를 바꾸지 않고 따라온다. 소유자를 놓은 뒤에는 배지가 없다.
TEST(MenuRegistry_BadgeChangesWithoutARebuild) {
    constexpr StringView bar = "Test.BadgeBar";
    SystemAllocator allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(registry.RegisterMenu(owner.Value(), bar, {.kind = MenuKind::ToolBar}));
    ui::ToolBarOverlay badge;
    REQUIRE(registry.AddEntry(
        owner.Value(), bar, "Main",
        {.kind = MenuEntryKind::Action,
         .name = "Jobs",
         .label = Text(Invariant("Jobs")),
         .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})},
         .liveOverlay =
             Delegate<ui::ToolBarOverlay()>::CreateLambda([&badge]() noexcept { return badge; })}));
    auto shaper =
        SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    ui::ToolBarBuilder builder(allocator, SharedPtr<ui::TextShaper>(shaper.Value()), {},
                               ui::ToolBarKind::Slim);
    REQUIRE(registry.FillToolBar(bar, builder, MenuFillContext()));
    auto made = builder.MakeToolBar();
    REQUIRE(made && made.Value()->BlockCount() == 1);
    const ui::ToolBarBlock* const block = made.Value()->BlockAt(0);
    CHECK(block->ShownOverlay() == ui::ToolBarOverlay{});

    const uint64 revision = registry.Revision();
    badge.icon = ui::icons::Plus;
    CHECK(block->ShownOverlay() == badge && registry.Revision() == revision);

    owner.Value().Reset();
    CHECK(block->ShownOverlay() == ui::ToolBarOverlay{});
}

// 꺼진 까닭은 툴팁을 열 때마다 묻는다. 소유자를 놓은 뒤에는 정해 둔 글만 보인다.
TEST(MenuRegistry_RowsSayWhyTheyAreOff) {
    constexpr StringView menuName = "Test.OffMenu";
    SystemAllocator allocator;
    MenuRegistry registry(allocator);
    auto owner = registry.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(registry.RegisterMenu(owner.Value(), menuName));
    bool busy = true;
    REQUIRE(registry.AddEntry(
        owner.Value(), menuName, "Main",
        {.kind = MenuEntryKind::Action,
         .name = "Build",
         .label = Text(Invariant("Build")),
         .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                    .canExecute =
                        Delegate<bool()>::CreateLambda([&busy]() noexcept { return !busy; }),
                    .toolTip = Text(Invariant("Builds the level")),
                    .describe = Delegate<Text()>::CreateLambda([&busy]() noexcept {
                        return busy ? Text(Invariant("Stop the game first")) : Text();
                    })}}));

    auto shaper =
        SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(allocator, allocator);
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
    REQUIRE((shaper && overlay && anchor));
    REQUIRE(overlay.Value()->TryAddSlot(anchor.Value(), 0));
    ui::ManualClock clock;
    ui::Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(overlay.Value());
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(RegistryMenuArea, {}), 1));
    auto context = ui::MenuContext::ForElement(
        allocator, *overlay.Value(), SharedPtr<ui::TextShaper>(shaper.Value()), *anchor.Value());
    REQUIRE(context);
    ui::MenuBuilder builder(context.Value(), anchor.Value().Get());
    REQUIRE(registry.Fill(menuName, builder, MenuFillContext()));
    auto panel = builder.MakePanel();
    REQUIRE(panel);
    ui::MenuRow* row = nullptr;
    for (usize index = 0; row == nullptr && index < panel.Value()->ChildCount(); ++index) {
        row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(index));
    }

    REQUIRE(row != nullptr);
    CHECK(!row->IsEnabled());
    const auto tipIs = [&](StringView expected) noexcept {
        auto tip = row->MakeToolTip();
        return tip && FirstLabelText(*tip.Value()) == expected;
    };
    CHECK(tipIs("Stop the game first"));
    busy = false;
    CHECK(tipIs("Builds the level"));
    busy = true;
    owner.Value().Reset();
    CHECK(tipIs("Builds the level"));
}

} // namespace menu_registry_tool_bar_tests_file
