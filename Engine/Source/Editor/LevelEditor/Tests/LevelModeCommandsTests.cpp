#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Modes/LevelModeCommands.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <LevelEditor/LevelEditorIds.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 편집 모드를 켜는 명령과 모드 콤보 시험이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.6절,
// 51.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace level_mode_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::level_viewport_test;

namespace {

constexpr float CommandTestLabelSize = 9.0f;
// 단축키를 받는 모드 수(Shift+1–9)와 그보다 하나 많은 시험 모드 수(Selection 빼고)다.
constexpr usize ShortcutModeCount = 9;
constexpr usize ManyModeCount = 9;
constexpr StringView ManyModeIds[ManyModeCount] = {"A", "B", "C", "D", "E", "F", "G", "H", "I"};

constexpr ui::KeyChord ShiftDigit(input::Key digit) noexcept {
    return {.key = digit, .shift = true};
}

constexpr Guid TestCommand(uint64 number) noexcept {
    return Guid{ScriptModeCommandDomain, number};
}

// 셸의 명령, 메뉴, 확장 등록부와 모드 관리자다.
struct CommandScene {
    explicit CommandScene(Allocator& memory) noexcept
        : allocator(memory), modes(memory), commands(memory), menus(memory), extensions(memory),
          generic(memory), app(memory), script(memory), modeCommands(memory) {
    }

    ~CommandScene() {
        modeCommands.Stop();
        toolBarOwner.Reset();
        genericToken.Reset();
    }

    bool Start(bool withGeneric = true) noexcept {
        ProvideModeServices(modes);
        modes.SetBlockQuery(
            Delegate<EditorModeBlock()>::CreateLambda([this]() noexcept { return block; }));
        auto owner = menus.CreateOwner("Shell");
        auto made = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (!owner || !made ||
            !menus.RegisterMenu(owner.Value(), ShellMainToolBarName, {.kind = MenuKind::ToolBar})) {
            return false;
        }

        toolBarOwner = Move(owner.Value());
        shaper = made.Value();
        return !withGeneric || AddGeneric();
    }

    bool AddGeneric() noexcept {
        auto registered = commands.RegisterSet(GenericCommandSetName, generic);
        if (!registered) {
            return false;
        }

        genericToken = Move(registered.Value());
        return true;
    }

    Result<void> StartCommands() noexcept {
        return modeCommands.Start(
            {.modes = &modes, .commands = &commands, .extensions = &extensions, .menus = &menus});
    }

    // 글을 원문 언어로 푼 것이 expected인지다.
    bool Reads(const Text& text, StringView expected) noexcept {
        auto label = ui::MakePlainLabel(allocator, shaper, text, CommandTestLabelSize);
        return label && label.Value()->GetText() == expected;
    }

    const ui::CommandInfo* Info(Guid command) noexcept {
        const ui::CommandSet* set = commands.FindSet(LevelEditorModesCommandSetName);
        return set != nullptr ? set->Find(command) : nullptr;
    }

    // 지금 등록부로 지은 주 툴바다.
    SharedPtr<ui::ToolBar> FillBar() noexcept {
        ui::ToolBarBuilder builder(allocator, shaper, {}, ui::ToolBarKind::Slim);
        builder.SetLabelVisibility(false);
        if (!menus.FillToolBar(ShellMainToolBarName, builder, MenuFillContext{})) {
            return {};
        }

        auto bar = builder.MakeToolBar();
        return bar ? bar.Value() : SharedPtr<ui::ToolBar>();
    }

    SharedPtr<ui::MenuPanel> FillMenu() noexcept {
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [this](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(allocator, shaper, text, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!menus.Fill(LevelEditorModesMenuName, builder, MenuFillContext{})) {
            return {};
        }

        auto panel = builder.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>();
    }

    Allocator& allocator;
    EditorModeManager modes;
    EditorCommands commands;
    MenuRegistry menus;
    ShellExtensions extensions;
    ui::CommandSet generic;
    ui::Application app;
    ModeScript script;
    SharedPtr<ui::TextShaper> shaper;
    CommandSetToken genericToken;
    MenuOwnerToken toolBarOwner;
    EditorModeBlock block = EditorModeBlock::None;
    LevelModeCommands modeCommands;
};

void CollectRows(ui::Element& element, Array<ui::MenuRow*>& rows) noexcept {
    if (ui::MenuRow* row = ui::ElementCast<ui::MenuRow>(&element)) {
        CHECK(rows.TryPushBack(row));
        return;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        CollectRows(*element.ChildAt(index), rows);
    }
}

} // namespace

// 기본 단축키는 목록 순서대로 Shift+1부터 Shift+9까지이고 열째부터는 없다.
TEST(LevelModeCommands_ShortcutsFollowOrder) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    InlineArray<EditorModeToken, ManyModeCount> tokens;
    for (usize index = 0; index < ManyModeCount; ++index) {
        auto token = RegisterScriptedMode(scene.modes, scene.script, ManyModeIds[index], index + 1);
        REQUIRE(token);
        REQUIRE(tokens.TryPushBack(Move(token.Value())));
    }

    REQUIRE(scene.StartCommands());
    constexpr input::Key keys[ShortcutModeCount] = {
        input::Key::Digit1, input::Key::Digit2, input::Key::Digit3,
        input::Key::Digit4, input::Key::Digit5, input::Key::Digit6,
        input::Key::Digit7, input::Key::Digit8, input::Key::Digit9};
    REQUIRE(scene.modes.Count() == ManyModeCount + 1);
    for (usize index = 0; index < scene.modes.Count(); ++index) {
        const ui::CommandInfo* info = scene.Info(scene.modes.At(index).command);
        REQUIRE(info != nullptr);
        const ui::KeyChord expected =
            index < ShortcutModeCount ? ShiftDigit(keys[index]) : ui::KeyChord{};
        CHECK(info->defaults.primary == expected);
        CHECK(info->defaults.secondary == ui::KeyChord{});
    }

    const ui::CommandInfo* first = scene.Info(SelectionModeCommand);
    REQUIRE(first != nullptr);
    CHECK(scene.Reads(first->label, "Selection"));
    CHECK(scene.Reads(first->description, "Activate Mode: Selection"));
    CHECK(scene.Reads(first->category, "Editor Modes"));
}

// 단축키와 명령이 모드를 켜고, 레벨이 없으면 Selection만 켤 수 있다.
TEST(LevelModeCommands_Activate) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    auto token = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    REQUIRE(token);
    CHECK(scene.modeCommands.Commands() == nullptr);
    CHECK(!scene.modeCommands.Process(ShiftDigit(input::Key::Digit2), false));
    REQUIRE(scene.StartCommands());
    CHECK(scene.StartCommands().Error() == ErrorCode::AlreadyExists);
    const ui::CommandList* list = scene.modeCommands.Commands();
    REQUIRE(list != nullptr);
    CHECK(list->IsChecked(SelectionModeCommand));
    CHECK(!list->IsChecked(TestCommand(1)));

    CHECK(scene.modeCommands.Process(ShiftDigit(input::Key::Digit2), false));
    CHECK(scene.modes.ActiveId() == "A");
    CHECK(list->IsChecked(TestCommand(1)));
    CHECK(!list->IsChecked(SelectionModeCommand));
    // 없는 자리의 키는 받지 않는다.
    CHECK(!scene.modeCommands.Process(ShiftDigit(input::Key::Digit3), false));
    CHECK(list->Execute(SelectionModeCommand));
    CHECK(scene.modes.ActiveId() == SelectionModeId);

    scene.block = EditorModeBlock::NoLevel;
    CHECK(list->IsEnabled(SelectionModeCommand));
    CHECK(!list->IsEnabled(TestCommand(1)));
    CHECK(!list->Execute(TestCommand(1)));
    CHECK(scene.modes.ActiveId() == SelectionModeId);
    // Tryout 중에는 켤 수 있다(편집만 막는다).
    scene.block = EditorModeBlock::Tryout;
    CHECK(list->IsEnabled(TestCommand(1)));
}

// 모드가 늘고 줄면 명령을 새로 만들고, 사용자가 고친 단축키는 남는다.
TEST(LevelModeCommands_ListChangeKeepsUserKeys) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    auto a = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    REQUIRE(a);
    REQUIRE(scene.StartCommands());
    const ui::CommandInfo* info = scene.Info(TestCommand(1));
    REQUIRE(info != nullptr);
    const ui::KeyChord user{.key = input::Key::F6};
    REQUIRE(scene.commands.Bindings().SetChord(*info, 0, user));

    auto b = RegisterScriptedMode(scene.modes, scene.script, "B", 2);
    REQUIRE(b);
    info = scene.Info(TestCommand(1));
    REQUIRE(info != nullptr && scene.Info(TestCommand(2)) != nullptr);
    CHECK(scene.commands.Bindings().Chords(*info).primary == user);
    CHECK(scene.modeCommands.Process(user, false));
    CHECK(scene.modes.ActiveId() == "A");

    // 켜진 모드를 놓으면 Selection이 되고 그 명령은 사라진다.
    a.Value().Reset();
    CHECK(scene.modes.ActiveId() == SelectionModeId);
    CHECK(scene.Info(TestCommand(1)) == nullptr);
    CHECK(!scene.modeCommands.Process(user, false));
    REQUIRE(scene.modeCommands.Commands() != nullptr);
    CHECK(scene.modeCommands.Commands()->IsChecked(SelectionModeCommand));
    CHECK(scene.modeCommands.Process(ShiftDigit(input::Key::Digit2), false));
    CHECK(scene.modes.ActiveId() == "B");
}

// 사용자가 고른 키가 잠깐 기본과 같아져도 지우지 않는다. 기본은 목록의 자리에서 나온다.
TEST(LevelModeCommands_UserKeyEqualToMovedDefault) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    auto a = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    auto b = RegisterScriptedMode(scene.modes, scene.script, "B", 2);
    REQUIRE(a && b);
    REQUIRE(scene.StartCommands());
    const ui::KeyChord user = ShiftDigit(input::Key::Digit2);
    const ui::CommandInfo* info = scene.Info(TestCommand(2));
    REQUIRE(info != nullptr);
    CHECK(info->defaults.primary == ShiftDigit(input::Key::Digit3));
    REQUIRE(scene.commands.Bindings().SetChord(*info, 0, user));

    a.Value().Reset();
    info = scene.Info(TestCommand(2));
    REQUIRE(info != nullptr);
    CHECK(info->defaults.primary == user);
    CHECK(!scene.commands.Bindings().DiffersFromDefault(*info));

    a = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    REQUIRE(a);
    // 같은 순서면 나중에 등록한 것이 뒤에 온다. 앞에 모드가 하나 더 있어야 기본이 옮겨 간다.
    b.Value().Reset();
    b = RegisterScriptedMode(scene.modes, scene.script, "B", 2);
    REQUIRE(b);
    info = scene.Info(TestCommand(2));
    REQUIRE(info != nullptr);
    CHECK(info->defaults.primary == ShiftDigit(input::Key::Digit3));
    CHECK(scene.commands.Bindings().Chords(*info).primary == user);
}

// 주 창에서는 초점이 어디에 있든 듣는다. 모드 목록이 바뀐 뒤에도 한 번만 실행한다.
TEST(LevelModeCommands_MainWindowKeys) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    auto a = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    REQUIRE(a);
    REQUIRE(scene.StartCommands());
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    scene.app.SetRoot(root.Value());
    scene.extensions.AttachWindowCommands(scene.app);
    const auto press = [&scene](input::Key key) noexcept {
        (void)scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
        (void)scene.app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)scene.app.RouteKey(0, input::InputEvent::KeyUp(key));
        (void)scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    };
    press(input::Key::Digit2);
    CHECK(scene.modes.ActiveId() == "A");
    CHECK(scene.script.Take("E"));

    ModeScript second(allocator);
    auto b = RegisterScriptedMode(scene.modes, second, "B", 2);
    REQUIRE(b);
    press(input::Key::Digit3);
    CHECK(scene.modes.ActiveId() == "B");
    CHECK(scene.script.Take("X"));
    CHECK(second.Take("E"));
    press(input::Key::Digit1);
    CHECK(scene.modes.ActiveId() == SelectionModeId);

    scene.modeCommands.Stop();
    press(input::Key::Digit2);
    CHECK(scene.modes.ActiveId() == SelectionModeId);
    scene.extensions.Detach();
    scene.app.SetRoot({});
}

// 콤보는 켜진 모드의 이름을 글자로 보이고, 메뉴 행은 모드마다 하나다.
TEST(LevelModeCommands_ComboAndMenu) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start());
    auto token = RegisterScriptedMode(scene.modes, scene.script, "A", 1);
    REQUIRE(token);
    REQUIRE(scene.StartCommands());
    const auto comboReads = [&scene](StringView expected) noexcept {
        const SharedPtr<ui::ToolBar> bar = scene.FillBar();
        if (!bar || bar->BlockCount() != 1) {
            return false;
        }

        const ui::ToolBarBlock& block = *bar->BlockAt(0);
        return block.kind == ui::ToolBarBlockKind::ComboButton && block.labelVisibility &&
               block.labelVisibility.Value() &&
               bar->BlockStyleName(0) == ui::EditorModesToolBarStyleName &&
               scene.Reads(block.label, expected);
    };
    CHECK(comboReads("Selection Mode"));
    REQUIRE(scene.modes.Activate("A"));
    CHECK(comboReads("Test Mode"));

    const SharedPtr<ui::MenuPanel> menu = scene.FillMenu();
    REQUIRE(menu);
    Array<ui::MenuRow*> rows(allocator);
    CollectRows(*menu, rows);
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0]->LabelText() == "Selection");
    CHECK(rows[1]->LabelText() == "Test");
    for (const ui::MenuRow* row : rows) {
        CHECK(row->CheckKind() == ui::MenuCheckKind::Radio);
        CHECK(row->HasToolTip());
    }

    CHECK(!rows[0]->IsChecked());
    CHECK(rows[1]->IsChecked());

    // 메뉴가 열린 동안 모드가 사라져도 행은 앞 목록을 가리키고, 없는 모드는 켜지 않는다.
    token.Value().Reset();
    CHECK(scene.modes.Count() == 1);
    CHECK(!rows[1]->IsChecked());
    CHECK(rows[0]->IsChecked());
    CHECK(comboReads("Selection Mode"));
}

// 시작하지 못하면 아무것도 남기지 않고, 멈추면 셋, 메뉴, 콤보가 사라진다.
TEST(LevelModeCommands_StartAndStop) {
    SystemAllocator allocator;
    CommandScene scene(allocator);
    REQUIRE(scene.Start(false));
    scene.modeCommands.Stop();
    CHECK(scene.StartCommands().Error() == ErrorCode::NotFound);
    CHECK(scene.modeCommands.Commands() == nullptr);
    CHECK(!scene.menus.IsRegistered(LevelEditorModesMenuName));

    REQUIRE(scene.AddGeneric());
    REQUIRE(scene.StartCommands());
    CHECK(scene.Info(SelectionModeCommand) != nullptr);
    CHECK(scene.menus.IsRegistered(LevelEditorModesMenuName));
    scene.modeCommands.Stop();
    scene.modeCommands.Stop();
    CHECK(scene.Info(SelectionModeCommand) == nullptr);
    CHECK(!scene.menus.IsRegistered(LevelEditorModesMenuName));
    const SharedPtr<ui::ToolBar> bar = scene.FillBar();
    CHECK(!bar || bar->BlockCount() == 0);
}

} // namespace level_mode_commands_tests_file

#endif
