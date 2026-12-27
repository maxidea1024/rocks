#include "../Private/Common/AndroidKeyConverter.h"

#include "../Private/Common/AndroidInputCodes.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace android_key_converter_tests_file {

using input::InputEventType;
using input::Key;
using platform::android::AndroidTextComposer;
using platform::android::CombiningAccentBit;
using platform::android::KeyEvents;
using platform::android::KeyInput;
namespace android = platform::android;

// AKEY_EVENT_ACTION_MULTIPLE이다(소프트 키보드의 옛 동작).
constexpr int32 KeyActionMultiple = 2;

constexpr int32 KeyCodeE = android::KeyCodeA + ('E' - 'A');

KeyInput Press(int32 code, uint32 character) {
    KeyInput key;
    key.code = code;
    key.action = android::KeyActionDown;
    key.character = character;
    return key;
}

// 누름은 키 다음에 문자다. 반복도 문자를 넣는다. 뗌은 키뿐이다.
TEST(AndroidKeyConverter_KeyThenText) {
    AndroidTextComposer composer;
    KeyEvents out;
    KeyInput key = Press(android::KeyCodeA, 'a');
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 2);
    CHECK(out.items[0].type == InputEventType::KeyDown && out.items[0].key == Key::A);
    CHECK(!out.items[0].repeat);
    CHECK(out.items[1].type == InputEventType::Text && out.items[1].codePoint == 'a');

    key.repeatCount = 1;
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 2);
    CHECK(out.items[0].repeat);
    CHECK(out.items[1].codePoint == 'a');

    key.action = android::KeyActionUp;
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::KeyUp && out.items[0].key == Key::A);
}

// 테이블에 없어도 문자가 있으면 문자만 넣고 소비한다. 뗌도 소비하지만 만들 것이 없다.
TEST(AndroidKeyConverter_CharacterWithoutAKeyIsText) {
    const int32 codes[] = {android::KeyCodeAt, android::KeyCodePound, android::KeyCodeStar,
                           android::KeyCodePlus};
    for (const int32 code : codes) {
        AndroidTextComposer composer;
        KeyEvents out;
        KeyInput key = Press(code, '@');
        CHECK(android::ConvertKey(composer, key, out));
        REQUIRE(out.count == 1);
        CHECK(out.items[0].type == InputEventType::Text && out.items[0].codePoint == '@');
        key.action = android::KeyActionUp;
        CHECK(android::ConvertKey(composer, key, out));
        CHECK(out.count == 0);
    }
}

// 언어 자판이 키코드를 바꿔도 키는 자리를 따르고 문자는 자판을 따른다. 문자가 없는 조합(Ctrl)과
// 뗌도 같은 키다.
TEST(AndroidKeyConverter_KeysFollowThePosition) {
    constexpr int32 ScanCodeRightBracket = android::ScanCodeQ + 11;
    AndroidTextComposer composer;
    KeyEvents out;
    KeyInput key = Press(android::KeyCodePlus, '+');
    key.scanCode = ScanCodeRightBracket;
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 2);
    CHECK(out.items[0].type == InputEventType::KeyDown && out.items[0].key == Key::RightBracket);
    CHECK(out.items[1].codePoint == '+');

    key.character = 0;
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].key == Key::RightBracket);

    key.action = android::KeyActionUp;
    CHECK(android::ConvertKey(composer, key, out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::KeyUp && out.items[0].key == Key::RightBracket);

    // Z 왼쪽에 하나 더 있는 키는 문자만이다.
    KeyInput extra = Press(android::KeyCodeBackslash, '<');
    extra.scanCode = android::ScanCodeIsoExtra;
    CHECK(android::ConvertKey(composer, extra, out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::Text && out.items[0].codePoint == '<');
}

// 키도 문자도 모르면 OS가 받는다. Back은 문자가 없어도 소비한다.
TEST(AndroidKeyConverter_UnknownKeysGoToTheSystem) {
    AndroidTextComposer composer;
    KeyEvents out;
    CHECK(!android::ConvertKey(composer, Press(android::KeyCodeVolumeUp, 0), out));
    CHECK(out.count == 0);
    CHECK(android::ConvertKey(composer, Press(android::KeyCodeBack, 0), out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].key == Key::Back);

    // Enter의 문자('\n')는 제어 문자라 키만이다.
    CHECK(android::ConvertKey(composer, Press(android::KeyCodeEnter, '\n'), out));
    REQUIRE(out.count == 1);
    CHECK(out.items[0].key == Key::Enter);

    KeyInput multiple = Press(android::KeyCodeA, 'a');
    multiple.action = KeyActionMultiple;
    CHECK(android::ConvertKey(composer, multiple, out));
    CHECK(out.count == 0);
}

// 악센트 키는 키만 보내고 기다린다. 합쳐지지 않으면 키 뒤에 문자 둘이다.
TEST(AndroidKeyConverter_AccentsWaitForTheNextKey) {
    constexpr uint32 Acute = 0x00B4;
    AndroidTextComposer composer;
    KeyEvents out;
    const KeyInput accent = Press(android::KeyCodeApostrophe, Acute | CombiningAccentBit);
    CHECK(android::ConvertKey(composer, accent, out));
    CHECK(out.count == 1);

    // 악센트 키를 떼도 기다린다.
    KeyInput release = accent;
    release.action = android::KeyActionUp;
    CHECK(android::ConvertKey(composer, release, out));
    CHECK(composer.PendingAccent(0) == Acute);

    KeyInput letter = Press(KeyCodeE, 'e');
    CHECK(android::ConvertKey(composer, letter, out));
    REQUIRE(out.count == android::MaxKeyEvents);
    CHECK(out.items[0].type == InputEventType::KeyDown);
    CHECK(out.items[1].codePoint == Acute && out.items[2].codePoint == 'e');

    CHECK(android::ConvertKey(composer, accent, out));
    letter.composed = 0x00E9;
    CHECK(android::ConvertKey(composer, letter, out));
    REQUIRE(out.count == 2);
    CHECK(out.items[1].codePoint == 0x00E9);
}

// 왼쪽 Alt는 단축키라 문자가 없고, 오른쪽 Alt(AltGr)는 문자를 넣는다. 다른 상태는 상관없다.
TEST(AndroidKeyConverter_LeftAltTypesNothing) {
    constexpr int32 MetaShiftOn = 0x01;
    const int32 left = android::MetaAltOn | android::MetaAltLeftOn;
    const int32 right = android::MetaAltOn | android::MetaAltRightOn;
    CHECK(android::TypesCharacter(0));
    CHECK(android::TypesCharacter(MetaShiftOn));
    CHECK(!android::TypesCharacter(left));
    CHECK(!android::TypesCharacter(android::MetaAltOn));
    CHECK(!android::TypesCharacter(android::MetaAltLeftOn));
    CHECK(!android::TypesCharacter(left | MetaShiftOn));
    CHECK(android::TypesCharacter(right));
    CHECK(android::TypesCharacter(left | right));
}

} // namespace android_key_converter_tests_file
