#include "../../../Runtime/ConsoleUi/Tests/ConsoleTestScene.h"
#include "../Private/Console/ConsoleInput.h"
#include "ShellTestShaper.h"

#include <ConsoleUi/ConsoleSession.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>

// 상태 표시줄 콘솔 입력 시험이다(Docs/Design/RocksStrata 44.4.3 2): 콘솔 키가 글자로 들어가지 않음,
// Esc와 초점 되돌리기.
namespace console_input_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::ui::console_test;

namespace {

constexpr Vec2 ConsoleTestViewport{800, 400};

} // namespace

TEST(ConsoleInput_KeysTypeRunAndGiveFocusBack) {
    ConsoleScene scene;
    ui::ConsoleSession console(scene.allocator, scene.config.Get(), {});
    ui::Application app(scene.allocator);
    auto shaper = SharedPtr<ShellTestShaper>::TryMake(scene.allocator, scene.allocator);
    auto host = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(scene.allocator, scene.allocator);
    auto button = SharedPtr<ui::Button>::TryMake(scene.allocator, scene.allocator);
    auto input = SharedPtr<ConsoleInput>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(shaper && host && column && button && input);
    int32 cycles = 0;
    REQUIRE(input.Value()->Initialize(
        {.console = &console,
         .shaper = shaper.Value(),
         .spacing = 4.0f,
         .isConsoleKey = Delegate<bool(const ui::KeyChord&)>::CreateLambda(
             [](const ui::KeyChord& chord) noexcept {
                 return chord == ui::KeyChord{.key = input::Key::Grave};
             }),
         .onConsoleKey = Delegate<void()>::CreateLambda([&cycles]() noexcept { ++cycles; })}));
    CHECK(input.Value()->Initialize({}).Error() == ErrorCode::AlreadyExists);
    CHECK(input.Value()->FocusInput(false).Error() == ErrorCode::NotReady);
    REQUIRE(column.Value()->TryAddSlot(button.Value(), ui::Auto));
    REQUIRE(column.Value()->TryAddSlot(input.Value(), ui::Auto));
    REQUIRE(host.Value()->TryAddChild(column.Value()));
    app.SetRoot(host.Value());
    const auto frame = [&app]() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ConsoleTestViewport, {}), 1).IsOk();
    };
    const auto key = [&app](input::Key pressed) noexcept {
        auto down = app.RouteKey(0, input::InputEvent::KeyDown(pressed));
        auto up = app.RouteKey(0, input::InputEvent::KeyUp(pressed));
        return down && up;
    };
    const auto type = [&app](StringView text) noexcept {
        for (usize index = 0; index < text.ByteCount(); ++index) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])));
        }
    };
    REQUIRE(frame());
    ui::SuggestionTextBox& box = *input.Value()->Input();
    REQUIRE(app.SetFocus(0, *button.Value()));

    // 명령이 초점을 옮긴 뒤 따라온 글자는 버리고 그다음 글자는 넣는다.
    REQUIRE(input.Value()->FocusInput(true));
    CHECK(input.Value()->HasInputFocus());
    type("`");
    CHECK(box.GetText().IsEmpty());
    type("console_test");
    CHECK(box.GetText() == "console_test" && box.IsShowingSuggestions());

    // 콘솔 키는 순환만 부르고 글자를 남기지 않는다. 다른 수정키 조합은 보통 글자다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Grave)));
    type("`");
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Grave, true)));
    type("`");
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Grave)));
    CHECK(cycles == 1 && box.GetText() == "console_test");
    type("~");
    CHECK(box.GetText() == "console_test~");

    // Esc: 글자를 지우고(제안이 없다), 비어 있으면 전 초점으로 돌아간다.
    REQUIRE(frame());
    CHECK(!box.IsShowingSuggestions());
    REQUIRE(key(input::Key::Escape));
    CHECK(box.GetText().IsEmpty() && input.Value()->HasInputFocus());
    REQUIRE(key(input::Key::Escape));
    CHECK(!input.Value()->HasInputFocus() && app.GetFocus(0) == button.Value());

    // Enter가 줄을 실행하고 비운다.
    REQUIRE(input.Value()->FocusInput(true));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Grave)));
    type("strata.console_test.amount 9");
    REQUIRE(key(input::Key::Enter));
    CHECK(box.GetText().IsEmpty() && AmountIs(scene, 9));
    REQUIRE(console.History().Lines().Size() == 1);

    // 전 초점 요소가 사라졌으면 초점을 비운다.
    REQUIRE(app.SetFocus(0, *button.Value()));
    REQUIRE(input.Value()->FocusInput(false));
    REQUIRE(column.Value()->RemoveChild(*button.Value()));
    REQUIRE(frame());
    input.Value()->RestoreFocus();
    CHECK(!app.GetFocus(0));
}

} // namespace console_input_tests_file
