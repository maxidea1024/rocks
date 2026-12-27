#include "../Private/Common/AndroidTextComposer.h"

#include "../Private/Common/AndroidInputCodes.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace android_text_composer_tests_file {

using platform::android::AndroidTextComposer;
using platform::android::CombiningAccentBit;
using platform::android::MaxComposedCharacters;
namespace android = platform::android;

constexpr int32 Keyboard = 5;
constexpr int32 OtherKeyboard = 6;

constexpr uint32 Acute = 0x00B4;
constexpr uint32 Grave = 0x0060;
constexpr uint32 AcuteE = 0x00E9;

// 문자는 그대로, 제어 문자와 문자 없는 키는 아무것도 아니다.
TEST(AndroidTextComposer_PrintableCharactersPass) {
    AndroidTextComposer composer;
    uint32 text[MaxComposedCharacters] = {};
    const uint32 printable[] = {' ', 'a', '~', 0x80, 0xAC00};
    for (const uint32 character : printable) {
        REQUIRE(composer.Accept(Keyboard, character, 0, text) == 1);
        CHECK(text[0] == character);
    }

    const uint32 silent[] = {0, '\t', '\n', 0x1B, 0x1F, 0x7F};
    for (const uint32 character : silent) {
        CHECK(composer.Accept(Keyboard, character, 0, text) == 0);
        CHECK(composer.PendingAccent(Keyboard) == 0);
    }
}

// 악센트는 다음 문자까지 기다렸다가 합친 문자 하나가 된다.
TEST(AndroidTextComposer_AccentCombinesWithTheNextCharacter) {
    AndroidTextComposer composer;
    uint32 text[MaxComposedCharacters] = {};
    CHECK(android::BaseCharacter(Acute | CombiningAccentBit) == Acute);
    CHECK(android::BaseCharacter('e') == 'e');
    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    CHECK(composer.PendingAccent(Keyboard) == Acute);

    // Shift처럼 문자가 없는 키는 악센트를 지우지 않는다.
    CHECK(composer.Accept(Keyboard, 0, 0, text) == 0);
    CHECK(composer.PendingAccent(Keyboard) == Acute);

    REQUIRE(composer.Accept(Keyboard, 'e', AcuteE, text) == 1);
    CHECK(text[0] == AcuteE);
    CHECK(composer.PendingAccent(Keyboard) == 0);
}

// 합쳐지지 않으면 악센트와 문자를 차례로 낸다. 문자가 제어 문자면 악센트만 낸다.
TEST(AndroidTextComposer_AccentThatDoesNotCombineIsKept) {
    AndroidTextComposer composer;
    uint32 text[MaxComposedCharacters] = {};
    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    REQUIRE(composer.Accept(Keyboard, 'x', 0, text) == 2);
    CHECK(text[0] == Acute && text[1] == 'x');

    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    REQUIRE(composer.Accept(Keyboard, '\n', 0, text) == 1);
    CHECK(text[0] == Acute);
    CHECK(composer.PendingAccent(Keyboard) == 0);
}

// 악센트 뒤의 악센트다. 합쳐지면 하나, 아니면 앞의 것을 내고 새것이 기다린다.
TEST(AndroidTextComposer_AccentAfterAccent) {
    AndroidTextComposer composer;
    uint32 text[MaxComposedCharacters] = {};
    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    REQUIRE(composer.Accept(Keyboard, Grave | CombiningAccentBit, 0, text) == 1);
    CHECK(text[0] == Acute);
    CHECK(composer.PendingAccent(Keyboard) == Grave);
    REQUIRE(composer.Accept(Keyboard, Grave | CombiningAccentBit, Grave, text) == 1);
    CHECK(text[0] == Grave);
    CHECK(composer.PendingAccent(Keyboard) == 0);
}

// 악센트는 장치마다다. 다른 장치의 문자와 포커스 상실은 버린다. 악센트가 없으면 합친 값은 무시한다.
TEST(AndroidTextComposer_AccentBelongsToOneDevice) {
    AndroidTextComposer composer;
    uint32 text[MaxComposedCharacters] = {};
    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    CHECK(composer.PendingAccent(OtherKeyboard) == 0);
    REQUIRE(composer.Accept(OtherKeyboard, 'e', AcuteE, text) == 1);
    CHECK(text[0] == 'e');
    CHECK(composer.PendingAccent(Keyboard) == 0);

    CHECK(composer.Accept(Keyboard, Acute | CombiningAccentBit, 0, text) == 0);
    composer.Reset();
    CHECK(composer.PendingAccent(Keyboard) == 0);
    REQUIRE(composer.Accept(Keyboard, 'e', AcuteE, text) == 1);
    CHECK(text[0] == 'e');
}

} // namespace android_text_composer_tests_file
