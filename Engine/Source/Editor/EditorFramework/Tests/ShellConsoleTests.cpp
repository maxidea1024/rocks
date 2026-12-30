#include "../Private/Console/ConsoleInput.h"
#include "../Private/Console/ShellConsole.h"
#include "ShellTestShaper.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>

// 셸 콘솔과 상태 표시줄 콘솔 입력 시험이다(Docs/Design/RocksStrata 44.4.3 2): 실행·이력·제안,
// Tryout 문맥 고르기, 콘솔 키가 글자로 들어가지 않음, Esc와 초점 되돌리기.
namespace shell_console_tests_file {

using namespace rocks;
using namespace rocks::editor;

constinit CVar<int32> ConsoleTestVar =
    cvar::Var("strata.console_test.amount", 3).Help("Strata console test value");

namespace {

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId ConsoleTestContext{0x434f4e534f4c4554, 1};
// 기본 영역 테이블에 없는 이름의 첫 마디다.
constexpr StringView ConsoleTestRegion = "strata";
constexpr StringView ConsoleTestName = "strata.console_test.amount";
constexpr Vec2 ConsoleTestViewport{800, 400};

// 초기화한 config 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct ConsoleScene {
    ConsoleScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, ConsoleTestContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterConsoleRegion(ConsoleTestRegion));
        REQUIRE(config->Register(ConsoleTestVar));
    }

    ~ConsoleScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 한 번 쓴 글을 가진 콘솔 출력이다.
class TextSink final : public config::ConsoleSink {
public:
    explicit TextSink(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 그 문맥의 시험 값이 expected인지다(sync 뒤 `<이름>` 출력으로 읽는다).
bool AmountIs(ConsoleScene& scene, int32 expected) noexcept {
    auto sink = SharedPtr<TextSink>::TryMake(scene.allocator, scene.allocator);
    StringBuilder<> line(scene.allocator);
    return sink && scene.config->Sync() &&
           scene.config->ExecuteConsoleLine(ConsoleTestName, sink.Value()) &&
           line.TryAppendFormat("{} = {}", ConsoleTestName, expected) &&
           sink.Value()->text.View().Contains(line.View(), StringComparison::CaseSensitive);
}

} // namespace

TEST(ShellConsole_RunsLinesAndRemembersThem) {
    ConsoleScene scene;
    ShellConsole console(scene.allocator, scene.config.Get(), {});
    REQUIRE(console.IsAvailable());
    console.Execute("   ");
    CHECK(console.History().Lines().IsEmpty());
    console.Execute("strata.console_test.amount 8");
    CHECK(AmountIs(scene, 8));
    // 모르는 이름도 이력에 남는다(고쳐서 다시 넣을 수 있게 — UE와 같다).
    console.Execute("strata.console_test.nothing 1");
    REQUIRE(console.History().Lines().Size() == 2);
    CHECK(console.History().Lines()[0].View() == "strata.console_test.amount 8");

    Array<String> listed(scene.allocator);
    console.ListHistory(listed);
    REQUIRE(listed.Size() == 2);
    CHECK(listed[1].View() == "strata.console_test.nothing 1");
}

TEST(ShellConsole_SuggestsNamesUntilTheValue) {
    ConsoleScene scene;
    ShellConsole console(scene.allocator, scene.config.Get(), {});
    Array<String> names(scene.allocator);
    console.Suggest("CONSOLE_TEST", names);
    REQUIRE(names.Size() == 1);
    CHECK(names[0].View() == ConsoleTestName);
    names.Clear();
    console.Suggest("strata.console_test.amount ", names);
    CHECK(names.IsEmpty());
    console.Suggest("", names);
    CHECK(names.IsEmpty());
    console.Suggest(".", names);
    CHECK(!names.IsEmpty() && names.Size() <= MaxConsoleSuggestions);
}

TEST(ShellConsole_SpeaksToTheTryoutSession) {
    ConsoleScene editor;
    ConsoleScene session;
    config::ConfigContext* tryout = nullptr;
    ShellConsole console(
        editor.allocator, editor.config.Get(),
        ShellConsole::TryoutSettings::CreateLambda([&tryout]() noexcept { return tryout; }));
    tryout = session.config.Get();
    console.Execute("strata.console_test.amount 5");
    CHECK(AmountIs(session, 5) && AmountIs(editor, 3));
    tryout = nullptr;
    console.Execute("strata.console_test.amount 6");
    CHECK(AmountIs(session, 5) && AmountIs(editor, 6));

    ShellConsole none(editor.allocator, nullptr, {});
    CHECK(!none.IsAvailable());
    none.Execute("strata.console_test.amount 7");
    CHECK(none.History().Lines().IsEmpty() && AmountIs(editor, 6));
}

TEST(ConsoleInput_KeysTypeRunAndGiveFocusBack) {
    ConsoleScene scene;
    ShellConsole console(scene.allocator, scene.config.Get(), {});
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

} // namespace shell_console_tests_file
