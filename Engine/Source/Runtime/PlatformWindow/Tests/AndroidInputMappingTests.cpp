#include "../Private/Common/AndroidInputMapping.h"

#include "../Private/Common/AndroidInputCodes.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace android_input_mapping_tests_file {

using input::Key;
using platform::android::EventRoute;
namespace android = platform::android;

// AINPUT_EVENT_TYPE_FOCUS다(API 33). 창이 처리하지 않는 종류의 예다.
constexpr int32 UnknownEventType = 3;

// 전원 키다(AKEYCODE_POWER). OS가 받아야 하는 키의 예다.
constexpr int32 PowerKeyCode = 26;

// Android 입력 변환은 NDK 없이 도는 순수 함수라 모든 플랫폼에서 시험한다
// (Docs/Design/TouchInput.ko.md 4.2절).

// 이벤트의 종류와 소스가 갈래를 정한다. 소스는 비트 묶음이라 다른 묶음과 함께 와도 순서대로 고른다.
TEST(AndroidInputMapping_RoutesByTypeAndSource) {
    struct Case {
        int32 type;
        int32 source;
        EventRoute route;
    };

    const Case cases[] = {
        {android::EventTypeKey, android::SourceKeyboard, EventRoute::Key},
        {android::EventTypeKey, android::SourceKeyboard | android::SourceDpad, EventRoute::Key},
        {android::EventTypeKey, android::SourceDpad, EventRoute::Key},
        {android::EventTypeKey, 0, EventRoute::Key},
        {android::EventTypeKey, android::SourceGamepad, EventRoute::GamepadKey},
        {android::EventTypeKey, android::SourceKeyboard | android::SourceGamepad,
         EventRoute::GamepadKey},
        {android::EventTypeKey, android::SourceJoystick, EventRoute::GamepadKey},
        {android::EventTypeKey, android::SourceMouse, EventRoute::Discard},
        {android::EventTypeMotion, android::SourceJoystick, EventRoute::GamepadAxes},
        {android::EventTypeMotion, android::SourceMouse, EventRoute::Mouse},
        {android::EventTypeMotion, android::SourceTouchscreen, EventRoute::Touch},
        {android::EventTypeMotion, android::SourceStylus, EventRoute::Touch},
        {android::EventTypeMotion, android::SourceTouchscreen | android::SourceStylus,
         EventRoute::Touch},
        {android::EventTypeMotion, android::SourceTouchpad, EventRoute::Unhandled},
        {android::EventTypeMotion, android::SourceTrackball, EventRoute::Unhandled},
        {android::EventTypeMotion, 0, EventRoute::Unhandled},
        {UnknownEventType, android::SourceTouchscreen, EventRoute::Unhandled},
        {0, android::SourceKeyboard, EventRoute::Unhandled},
    };
    for (const Case& entry : cases) {
        CHECK(android::RouteEvent(entry.type, entry.source) == entry.route);
    }
}

// 키코드 구간(문자·숫자·기능·숫자 패드)의 양 끝과 낱개 키다.
TEST(AndroidInputMapping_KeysFollowPhysicalLayout) {
    struct Case {
        int32 code;
        Key key;
    };

    const Case cases[] = {
        {android::KeyCodeA, Key::A},
        {android::KeyCodeZ, Key::Z},
        {android::KeyCodeDigit0, Key::Digit0},
        {android::KeyCodeDigit9, Key::Digit9},
        {android::KeyCodeF1, Key::F1},
        {android::KeyCodeF12, Key::F12},
        {android::KeyCodeNumpad0, Key::Numpad0},
        {android::KeyCodeNumpad9, Key::Numpad9},
        {android::KeyCodeEscape, Key::Escape},
        {android::KeyCodeEnter, Key::Enter},
        {android::KeyCodeTab, Key::Tab},
        {android::KeyCodeBackspace, Key::Backspace},
        {android::KeyCodeSpace, Key::Space},
        {android::KeyCodeInsert, Key::Insert},
        {android::KeyCodeForwardDelete, Key::Delete},
        {android::KeyCodeMoveHome, Key::Home},
        {android::KeyCodeMoveEnd, Key::End},
        {android::KeyCodePageUp, Key::PageUp},
        {android::KeyCodePageDown, Key::PageDown},
        {android::KeyCodeDpadLeft, Key::Left},
        {android::KeyCodeDpadRight, Key::Right},
        {android::KeyCodeDpadUp, Key::Up},
        {android::KeyCodeDpadDown, Key::Down},
        {android::KeyCodeShiftLeft, Key::LeftShift},
        {android::KeyCodeShiftRight, Key::RightShift},
        {android::KeyCodeCtrlLeft, Key::LeftControl},
        {android::KeyCodeCtrlRight, Key::RightControl},
        {android::KeyCodeAltLeft, Key::LeftAlt},
        {android::KeyCodeAltRight, Key::RightAlt},
        {android::KeyCodeMetaLeft, Key::LeftSuper},
        {android::KeyCodeMetaRight, Key::RightSuper},
        {android::KeyCodeMinus, Key::Minus},
        {android::KeyCodeEquals, Key::Equals},
        {android::KeyCodeLeftBracket, Key::LeftBracket},
        {android::KeyCodeRightBracket, Key::RightBracket},
        {android::KeyCodeBackslash, Key::Backslash},
        {android::KeyCodeSemicolon, Key::Semicolon},
        {android::KeyCodeApostrophe, Key::Apostrophe},
        {android::KeyCodeComma, Key::Comma},
        {android::KeyCodePeriod, Key::Period},
        {android::KeyCodeSlash, Key::Slash},
        {android::KeyCodeGrave, Key::Grave},
        {android::KeyCodeCapsLock, Key::CapsLock},
        {android::KeyCodeNumpadAdd, Key::NumpadAdd},
        {android::KeyCodeNumpadSubtract, Key::NumpadSubtract},
        {android::KeyCodeNumpadMultiply, Key::NumpadMultiply},
        {android::KeyCodeNumpadDivide, Key::NumpadDivide},
        {android::KeyCodeNumpadDot, Key::NumpadDecimal},
        {android::KeyCodeNumpadEnter, Key::NumpadEnter},
        {android::KeyCodeBack, Key::Back},
        {android::KeyCodeBreak, Key::Pause},
    };
    for (const Case& entry : cases) {
        CHECK(android::KeyFromKeyCode(entry.code) == entry.key);
    }
}

// 모든 input::Key에 맞는 키코드가 있고, 한 키에 키코드가 둘 있지 않다.
TEST(AndroidInputMapping_EveryKeyHasOneKeyCode) {
    constexpr int32 LastKeyCode = 400;
    uint32 seen[input::KeyCount] = {};
    for (int32 code = 0; code <= LastKeyCode; ++code) {
        ++seen[static_cast<uint32>(android::KeyFromKeyCode(code))];
    }

    for (uint32 key = static_cast<uint32>(Key::None) + 1; key < input::KeyCount; ++key) {
        CHECK(seen[key] == 1);
    }
}

// OS나 문자 경로가 받을 키는 None이다. 구간 바로 밖과 음수도 None이다.
TEST(AndroidInputMapping_OtherKeyCodesAreNone) {
    const int32 codes[] = {
        0,
        -1,
        PowerKeyCode,
        android::KeyCodeVolumeUp,
        android::KeyCodeStar,
        android::KeyCodePound,
        android::KeyCodeAt,
        android::KeyCodePlus,
        android::KeyCodeMenu,
        android::KeyCodeDpadCenter,
        android::KeyCodeButtonA,
        android::KeyCodeButtonMode,
        android::KeyCodeF1 - 1,
        android::KeyCodeF12 + 1,
        android::KeyCodeNumpad0 - 1,
    };
    for (const int32 code : codes) {
        CHECK(android::KeyFromKeyCode(code) == Key::None);
    }
}

TEST(AndroidInputMapping_PressureIsClamped) {
    constexpr float NotANumber = __builtin_nanf("");
    CHECK(android::ClampPressure(0.25f) == 0.25f);
    CHECK(android::ClampPressure(0.0f) == 0.0f);
    CHECK(android::ClampPressure(1.0f) == 1.0f);
    CHECK(android::ClampPressure(3.5f) == 1.0f);
    CHECK(android::ClampPressure(-0.5f) == 0.0f);
    CHECK(android::ClampPressure(NotANumber) == 0.0f);
}

} // namespace android_input_mapping_tests_file
