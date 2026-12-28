#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Modes/EditorModesPanel.h"
#include "../Private/Modes/EditorModesTab.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <LevelEditor/LevelEditorIds.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Modes 패널과 그 탭 시험이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.7절, 51.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace editor_modes_panel_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::level_viewport_test;

namespace {

constexpr StringView NoSettingsText = "This mode has no settings.";
constexpr Guid PanelTestModeCommand{0x4D4F444550414E45ull, 1};
constexpr ui::KeyChord PanelTestModeChord{.key = input::Key::B, .control = true};
constexpr ui::KeyChord PanelTestDelete{.key = input::Key::Delete};

SharedPtr<ui::TextShaper> MakeModesShaper(Allocator& allocator) noexcept {
    auto made = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    return made ? SharedPtr<ui::TextShaper>(made.Value()) : SharedPtr<ui::TextShaper>();
}

const ui::TextLabel* FindModesLabel(const ui::Element& element) noexcept {
    if (const ui::TextLabel* label = ui::ElementCast<ui::TextLabel>(&element)) {
        return label;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (const ui::TextLabel* found = FindModesLabel(*element.ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

// 화면이 있는 모드 A 하나와 패널이다.
struct PanelScene {
    explicit PanelScene(Allocator& memory) noexcept
        : allocator(memory), modes(memory), script(memory), generic(memory), commands(memory) {
    }

    ~PanelScene() {
        panel.Reset();
        token.Reset();
        genericToken.Reset();
    }

    bool Start() noexcept {
        ProvideModeServices(modes);
        script.hasPanel = true;
        auto registered = RegisterScriptedMode(modes, script, "A", 1);
        if (!registered ||
            !generic.Add(GenericDeleteCommand, Invariant("Delete"), Invariant("Deletes"),
                         {.primary = PanelTestDelete, .secondary = {}}, Invariant("Test"))) {
            return false;
        }

        token = Move(registered.Value());
        auto set = commands.RegisterSet(GenericCommandSetName, generic);
        if (!set) {
            return false;
        }

        genericToken = Move(set.Value());
        shaper = MakeModesShaper(allocator);
        const PanelContext context{.allocator = allocator, .shaper = shaper, .commands = &commands};
        auto made = SharedPtr<EditorModesPanel>::TryMake(allocator, context,
                                                         EditorModesPanel::Args{.modes = &modes});
        if (!made) {
            return false;
        }

        panel = made.Value();
        return panel->Initialize().IsOk();
    }

    bool Shows(StringView message) const noexcept {
        return panel->ModeContent() == nullptr && panel->Message() != nullptr &&
               panel->Message()->GetText() == message && panel->ChildCount() == 1;
    }

    // script가 만든 화면을 그대로 담고 있는지다.
    bool ShowsMode() const noexcept {
        const SharedPtr<ui::Element> made = script.panel.Lock();
        return made && panel->ModeContent() == made.Get() && panel->Message() == nullptr &&
               panel->ChildCount() == 1;
    }

    bool Press(const ui::KeyChord& chord) noexcept {
        return panel->OnKeyEvent({.input = input::InputEvent::KeyDown(chord.key), .chord = chord})
            .IsHandled();
    }

    Allocator& allocator;
    EditorModeManager modes;
    ModeScript script;
    ui::CommandSet generic;
    EditorCommands commands;
    SharedPtr<ui::TextShaper> shaper;
    CommandSetToken genericToken;
    EditorModeToken token;
    SharedPtr<EditorModesPanel> panel;
};

} // namespace

// 화면은 다음 프레임에 바뀐다. 화면이 없거나 만들지 못하면 까닭을 글로 보인다.
TEST(EditorModesPanel_ContentFollowsMode) {
    SystemAllocator allocator;
    PanelScene scene(allocator);
    REQUIRE(scene.Start());
    CHECK(scene.panel->Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(scene.Shows(NoSettingsText));

    REQUIRE(scene.modes.Activate("A"));
    CHECK(scene.script.Take("E"));
    CHECK(scene.Shows(NoSettingsText));
    scene.panel->FlushPending();
    CHECK(scene.script.Take("U"));
    CHECK(scene.ShowsMode());
    // 바뀐 것이 없으면 다시 만들지 않는다.
    scene.panel->FlushPending();
    CHECK(scene.script.Take(""));

    REQUIRE(scene.modes.Activate(SelectionModeId));
    CHECK(scene.ShowsMode());
    scene.panel->FlushPending();
    CHECK(scene.Shows(NoSettingsText));
    CHECK(!scene.script.panel.Lock());

    scene.script.panelError = ErrorCode::Unsupported;
    REQUIRE(scene.modes.Activate("A"));
    scene.panel->FlushPending();
    CHECK(scene.Shows("The settings of this mode could not be shown: Unsupported"));
}

// 모드를 놓으면 그 화면을 곧바로 뗀다.
TEST(EditorModesPanel_ReleasedModeDropsContent) {
    SystemAllocator allocator;
    PanelScene scene(allocator);
    REQUIRE(scene.Start());
    REQUIRE(scene.modes.Activate("A"));
    scene.panel->FlushPending();
    REQUIRE(scene.ShowsMode());
    scene.token.Reset();
    CHECK(!scene.script.panel.Lock());
    CHECK(scene.panel->ChildCount() == 0);
    scene.panel->FlushPending();
    CHECK(scene.Shows(NoSettingsText));
}

// 화면이 받지 않은 키는 모드 명령 → 편집 명령 차례다.
TEST(EditorModesPanel_Keys) {
    SystemAllocator allocator;
    PanelScene scene(allocator);
    REQUIRE(scene.Start());
    ui::CommandSet set(allocator);
    REQUIRE(set.Add(PanelTestModeCommand, Invariant("Mode"), Invariant("Runs the mode"),
                    {.primary = PanelTestModeChord, .secondary = {}}, Invariant("Test")));
    ui::BindingManager bindings(allocator);
    REQUIRE(bindings.Register(set));
    int32 runs = 0;
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, set, bindings);
    REQUIRE(list);
    REQUIRE(list.Value()->Map(PanelTestModeCommand, {.execute = Delegate<void()>::CreateLambda(
                                                         [&runs]() noexcept { ++runs; })}));
    scene.script.commands = list.Value();

    // Selection에는 모드 명령이 없고, 지울 것도 없다.
    CHECK(!scene.Press(PanelTestModeChord));
    CHECK(!scene.Press(PanelTestDelete));
    REQUIRE(scene.modes.Activate("A"));
    CHECK(scene.script.Take("E"));
    CHECK(scene.Press(PanelTestModeChord));
    CHECK(runs == 1);
    CHECK(!scene.Press(PanelTestDelete));
    scene.script.editState = EditorModeEditState::Process;
    CHECK(scene.Press(PanelTestDelete));
    CHECK(scene.script.Take("Z"));
    CHECK(runs == 1);
}

// 탭은 화면이 있는 모드에서만 열리고 모드 이름을 단다. 사용자가 닫아도 모드는 그대로다.
TEST(EditorModesPanel_TabFollowsMode) {
    SystemAllocator allocator;
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    const SharedPtr<ui::TextShaper> shaper = MakeModesShaper(allocator);
    REQUIRE(area && shaper);
    PanelRegistry panels(
        allocator, *area.Value(),
        PanelLabelFactory::CreateLambda(
            [&allocator, &shaper](const Text& text, const ui::FontStyle& style) noexcept {
                return ui::MakeStyledLabel(allocator, shaper, text, style);
            }),
        {.shaper = shaper});
    REQUIRE(panels.Register(
        {.id = ShellViewportPanelId,
         .displayName = Loc("EditorModesPanelTests.Viewport", "Viewport"),
         .owner = "Shell",
         .makeContent = PanelContentFactory::CreateLambda([](const PanelContext& context) noexcept {
             using Made = Result<SharedPtr<ui::Element>>;
             auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
             return frame ? Made::Success(frame.Value()) : Made::Failure(frame.Error());
         })}));
    REQUIRE(panels.Open(ShellViewportPanelId));
    ShellExtensions extensions(allocator);
    EditorModeManager modes(allocator);
    ProvideModeServices(modes);
    ModeScript withPanel(allocator);
    withPanel.hasPanel = true;
    ModeScript without(allocator);
    auto a = RegisterScriptedMode(modes, withPanel, "A", 1);
    auto b = RegisterScriptedMode(modes, without, "B", 2);
    REQUIRE(a && b);
    EditorModesTab tab;
    REQUIRE(tab.Start({.modes = &modes, .extensions = &extensions}));
    CHECK(tab.Start({.modes = &modes, .extensions = &extensions}).Error() ==
          ErrorCode::AlreadyExists);
    extensions.Attach(panels);
    CHECK(panels.IsRegistered(EditorModesPanelId));
    CHECK(!panels.IsOpen(EditorModesPanelId));

    REQUIRE(modes.Activate("A"));
    CHECK(panels.IsOpen(EditorModesPanelId));
    const ui::Element* header = area.Value()->TabHeader(EditorModesPanelId);
    const ui::TextLabel* label = header != nullptr ? FindModesLabel(*header) : nullptr;
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Test");
    CHECK(withPanel.panel.Lock());

    REQUIRE(modes.Activate("B"));
    CHECK(!panels.IsOpen(EditorModesPanelId));
    // Window 메뉴로 열면 등록한 이름이고, 화면이 없다는 글이 보인다.
    REQUIRE(panels.Open(EditorModesPanelId));
    header = area.Value()->TabHeader(EditorModesPanelId);
    label = header != nullptr ? FindModesLabel(*header) : nullptr;
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Modes");
    CHECK(modes.ActiveId() == "B");
    const auto* opened =
        ui::ElementCast<EditorModesPanel>(panels.Content(EditorModesPanelId).Get());
    REQUIRE(opened != nullptr && opened->Message() != nullptr);
    CHECK(opened->Message()->GetText() == NoSettingsText);

    // 사용자가 닫아도 모드는 켜져 있다. 그 뒤 Selection으로 가도 문제가 없다.
    REQUIRE(modes.Activate("A"));
    REQUIRE(panels.Close(EditorModesPanelId));
    CHECK(modes.ActiveId() == "A");
    REQUIRE(modes.Activate(SelectionModeId));
    CHECK(!panels.IsOpen(EditorModesPanelId));

    // 멈추면 열린 탭을 닫고 등록을 놓는다.
    REQUIRE(modes.Activate("A"));
    CHECK(panels.IsOpen(EditorModesPanelId));
    tab.Stop();
    CHECK(!panels.IsRegistered(EditorModesPanelId));
    CHECK(!panels.IsOpen(EditorModesPanelId));
    REQUIRE(modes.Activate(SelectionModeId));
    tab.Stop();
    extensions.Detach();
}

} // namespace editor_modes_panel_tests_file

#endif
