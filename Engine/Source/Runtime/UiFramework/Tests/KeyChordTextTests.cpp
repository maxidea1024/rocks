#include "TextContextTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyChord.h>

// 단축키 글자 현지화 시험이다(Docs/Design/Localization 8.5절 "LZ3k3b 구현 규칙", 10장 단축키 글자
// 행 — UE FInputChord::GetInputText·EKeys 긴 표시 이름). pseudo 문맥은 출시 빌드에 없으므로 그
// 단언은 IsReleaseBuild에서 건너뛴다.
namespace key_chord_text_tests_file {

using namespace rocks;
using namespace rocks::ui;

// text를 context로 푼 글자다(풀지 못하면 시험 실패와 빈 글자).
ResolvedText ShownKeyText(const Text& text, const TextContextSnapshot& context) {
    auto shown = ResolveText(text, context);
    CHECK(shown);
    return shown ? Move(shown.Value()) : ResolvedText();
}

ResolvedText SourceKeyText(const Text& text) {
    return ShownKeyText(text, TextContextSnapshot::Source());
}

ResolvedText SourceChordText(const KeyChord& chord) {
    auto text = KeyChordText(chord);
    CHECK(text);
    return text ? SourceKeyText(text.Value()) : ResolvedText();
}

// pseudo 문맥이다(만들지 못하면 Fatal — 출시 빌드가 아닌 시험만 부른다).
TextContextSnapshot PseudoKeyContext() {
    auto pseudo = TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(), {});
    if (!pseudo) {
        platform::Fatal("The pseudo text context could not be created");
    }

    return Move(pseudo.Value());
}

} // namespace key_chord_text_tests_file

using namespace rocks;
using namespace rocks::ui;
using namespace key_chord_text_tests_file;

// 원문 문맥: UE 순서(Ctrl·Cmd·Alt·Shift)와 "+" 구분자, 이름 있는 키는 UE 긴 이름이다.
TEST(UiFramework_KeyChordTextFollowsTheUnrealOrderAndNames) {
    CHECK(SourceChordText({.key = input::Key::S, .shift = true, .control = true}).value.View() ==
          "Ctrl+Shift+S");
    // Mac의 Alt 키 이름은 Option이다(UE KeyName_Option).
    const StringView all = ROCKS_PLATFORM_MAC != 0 ? StringView("Ctrl+Cmd+Option+Shift+K")
                                                   : StringView("Ctrl+Cmd+Alt+Shift+K");
    CHECK(SourceChordText(
              {.key = input::Key::K, .shift = true, .control = true, .alt = true, .super = true})
              .value.View() == all);
    CHECK(SourceChordText({.key = input::Key::PageUp, .control = true}).value.View() ==
          "Ctrl+Page Up");
    CHECK(SourceChordText({.key = input::Key::NumpadEnter}).value.View() == "Num Enter");
    CHECK(SourceChordText({.key = input::Key::Space}).value.View() == "Space Bar");
    CHECK(SourceChordText({.key = input::Key::Digit0, .control = true}).value.View() == "Ctrl+0");
    CHECK(SourceChordText({.key = input::Key::Grave, .alt = true}).value.View().EndsWith("+`"));
    CHECK(SourceChordText({.key = input::Key::F5}).value.View() == "F5");
    CHECK(SourceChordText({.shift = true, .mouse = input::MouseButton::X1}).value.View() ==
          "Shift+Thumb Mouse Button");
    CHECK(SourceChordText({.gamepad = input::GamepadButton::South}).value.View() ==
          "Gamepad Face Button Bottom");
}

// 빈 단축키는 빈 값이고, 무효 단축키(수정키만·장치 둘)는 InvalidArgument다.
TEST(UiFramework_KeyChordTextEmptyAndInvalidChords) {
    auto empty = KeyChordText({});
    REQUIRE(empty);
    CHECK(empty.Value().IsValid() && empty.Value().IsEmpty());
    CHECK(KeyChordText({.control = true}).Error() == ErrorCode::InvalidArgument);
    CHECK(KeyChordText({.key = input::Key::A, .mouse = input::MouseButton::Left}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(KeyChordText({.key = input::Key::Count}).Error() == ErrorCode::InvalidArgument);
}

// 같은 단축키의 Text는 이력이 같다(메뉴 단축키 칸을 IsIdentical로 비교한다).
TEST(UiFramework_KeyChordTextIsIdenticalForTheSameChord) {
    const KeyChord chord{.key = input::Key::E, .shift = true, .control = true};
    auto first = KeyChordText(chord);
    auto second = KeyChordText(chord);
    auto other = KeyChordText({.key = input::Key::E, .control = true});
    REQUIRE(first && second && other);
    CHECK(first.Value().IsIdentical(second.Value()));
    CHECK(!first.Value().IsIdentical(other.Value()));
}

// 수정키 글자만: 구분자를 뒤에 붙이고, 수정키가 없으면 빈 값이다(키는 보지 않는다).
TEST(UiFramework_KeyChordModifierTextKeepsTheTrailingAppender) {
    CHECK(SourceKeyText(KeyChordModifierText({.shift = true, .control = true})).value.View() ==
          "Ctrl+Shift+");
    CHECK(SourceKeyText(KeyChordModifierText({.super = true})).value.View() == "Cmd+");
    const Text none = KeyChordModifierText({.key = input::Key::A});
    CHECK(none.IsValid() && none.IsEmpty());
}

// 모든 키·마우스·패드 값에 서로 다른 표시 이름이 있다(표 크기는 static_assert — 여기서는 글자).
TEST(UiFramework_KeyChordEveryInputHasADistinctDisplayName) {
    SystemAllocator allocator;
    Array<String> names(allocator);
    const auto add = [&](const Text& name) {
        ResolvedText shown = SourceKeyText(name);
        CHECK(!shown.value.IsEmpty());
        for (const String& earlier : names) {
            CHECK(earlier.View() != shown.value.View());
        }

        REQUIRE(names.TryPushBack(Move(shown.value)));
    };

    for (uint32 index = 1; index < input::KeyCount; ++index) {
        add(KeyDisplayName(static_cast<input::Key>(index)));
    }

    for (uint32 index = 0; index < input::MouseButtonCount; ++index) {
        add(MouseButtonDisplayName(static_cast<input::MouseButton>(index)));
    }

    for (uint32 index = 0; index < input::GamepadButtonCount; ++index) {
        add(GamepadButtonDisplayName(static_cast<input::GamepadButton>(index)));
    }

    CHECK(names.Size() ==
          input::KeyCount - 1 + input::MouseButtonCount + input::GamepadButtonCount);
}

// pseudo 문맥: 수정키·이름 있는 키는 대괄호를 갖고, 글자·숫자·억음은 값이라 그대로다.
TEST(UiFramework_KeyChordTextIsPseudoLocalized) {
    if (IsReleaseBuild) {
        return;
    }

    const TextContextSnapshot pseudo = PseudoKeyContext();
    CHECK(ShownKeyText(KeyDisplayName(input::Key::A), pseudo).value.View() == "A");
    CHECK(ShownKeyText(KeyDisplayName(input::Key::Digit7), pseudo).value.View() == "7");
    CHECK(ShownKeyText(KeyDisplayName(input::Key::Grave), pseudo).value.View() == "`");
    CHECK(ShownKeyText(KeyDisplayName(input::Key::PageUp), pseudo).value.View().StartsWith("["));
    CHECK(ShownKeyText(MouseButtonDisplayName(input::MouseButton::Left), pseudo)
              .value.View()
              .StartsWith("["));
    const Text modifiers = KeyChordModifierText({.control = true});
    const ResolvedText shownModifiers = ShownKeyText(modifiers, pseudo);
    CHECK(shownModifiers.value.View().StartsWith("[") && shownModifiers.value.View() != "Ctrl+");
    auto chord = KeyChordText({.key = input::Key::S, .control = true});
    REQUIRE(chord);
    const ResolvedText shownChord = ShownKeyText(chord.Value(), pseudo);
    CHECK(shownChord.value.View() != "Ctrl+S" && shownChord.value.View().Contains("S"));
}

// 번역이 쓰인다: 수정키 이름과 구분자 모두 catalog를 따른다.
TEST(UiFramework_KeyChordTextUsesTheCatalog) {
    const CatalogEntry entries[] = {
        {CodeKeyTextId("KeyChord.Control"), CodeTextSourceRevision("Ctrl"), "Strg"},
        {CodeKeyTextId("KeyChord.Appender"), CodeTextSourceRevision("+"), "-"},
        {CodeKeyTextId("KeyChord.Key.Delete"), CodeTextSourceRevision("Delete"), "Entf"}};
    const TextContextSnapshot german = MakeTestTextContext("de", Span<const CatalogEntry>(entries));
    auto chord = KeyChordText({.key = input::Key::Delete, .shift = true, .control = true});
    REQUIRE(chord);
    CHECK(ShownKeyText(chord.Value(), german).value.View() == "Strg-Shift-Entf");
    CHECK(SourceKeyText(chord.Value()).value.View() == "Ctrl+Shift+Delete");
}
