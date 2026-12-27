#include "../Common/AndroidInputCodes.h"

#include <android/input.h>
#include <android/keycodes.h>
#include <linux/input-event-codes.h>

// AndroidInputCodes.h의 상수가 NDK 헤더와 같은지 확인한다(다르면 컴파일되지 않는다).
namespace rocks::platform::android {

static_assert(KeyCodeBack == AKEYCODE_BACK);
static_assert(KeyCodeDigit0 == AKEYCODE_0);
static_assert(KeyCodeDigit9 == AKEYCODE_9);
static_assert(KeyCodeStar == AKEYCODE_STAR);
static_assert(KeyCodePound == AKEYCODE_POUND);
static_assert(KeyCodeDpadUp == AKEYCODE_DPAD_UP);
static_assert(KeyCodeDpadDown == AKEYCODE_DPAD_DOWN);
static_assert(KeyCodeDpadLeft == AKEYCODE_DPAD_LEFT);
static_assert(KeyCodeDpadRight == AKEYCODE_DPAD_RIGHT);
static_assert(KeyCodeDpadCenter == AKEYCODE_DPAD_CENTER);
static_assert(KeyCodeVolumeUp == AKEYCODE_VOLUME_UP);
static_assert(KeyCodeA == AKEYCODE_A);
static_assert(KeyCodeZ == AKEYCODE_Z);
static_assert(KeyCodeComma == AKEYCODE_COMMA);
static_assert(KeyCodePeriod == AKEYCODE_PERIOD);
static_assert(KeyCodeAltLeft == AKEYCODE_ALT_LEFT);
static_assert(KeyCodeAltRight == AKEYCODE_ALT_RIGHT);
static_assert(KeyCodeShiftLeft == AKEYCODE_SHIFT_LEFT);
static_assert(KeyCodeShiftRight == AKEYCODE_SHIFT_RIGHT);
static_assert(KeyCodeTab == AKEYCODE_TAB);
static_assert(KeyCodeSpace == AKEYCODE_SPACE);
static_assert(KeyCodeEnter == AKEYCODE_ENTER);
static_assert(KeyCodeBackspace == AKEYCODE_DEL);
static_assert(KeyCodeGrave == AKEYCODE_GRAVE);
static_assert(KeyCodeMinus == AKEYCODE_MINUS);
static_assert(KeyCodeEquals == AKEYCODE_EQUALS);
static_assert(KeyCodeLeftBracket == AKEYCODE_LEFT_BRACKET);
static_assert(KeyCodeRightBracket == AKEYCODE_RIGHT_BRACKET);
static_assert(KeyCodeBackslash == AKEYCODE_BACKSLASH);
static_assert(KeyCodeSemicolon == AKEYCODE_SEMICOLON);
static_assert(KeyCodeApostrophe == AKEYCODE_APOSTROPHE);
static_assert(KeyCodeSlash == AKEYCODE_SLASH);
static_assert(KeyCodeAt == AKEYCODE_AT);
static_assert(KeyCodePlus == AKEYCODE_PLUS);
static_assert(KeyCodeMenu == AKEYCODE_MENU);
static_assert(KeyCodePageUp == AKEYCODE_PAGE_UP);
static_assert(KeyCodePageDown == AKEYCODE_PAGE_DOWN);
static_assert(KeyCodeButtonA == AKEYCODE_BUTTON_A);
static_assert(KeyCodeButtonB == AKEYCODE_BUTTON_B);
static_assert(KeyCodeButtonC == AKEYCODE_BUTTON_C);
static_assert(KeyCodeButtonX == AKEYCODE_BUTTON_X);
static_assert(KeyCodeButtonY == AKEYCODE_BUTTON_Y);
static_assert(KeyCodeButtonZ == AKEYCODE_BUTTON_Z);
static_assert(KeyCodeButtonL1 == AKEYCODE_BUTTON_L1);
static_assert(KeyCodeButtonR1 == AKEYCODE_BUTTON_R1);
static_assert(KeyCodeButtonL2 == AKEYCODE_BUTTON_L2);
static_assert(KeyCodeButtonR2 == AKEYCODE_BUTTON_R2);
static_assert(KeyCodeButtonThumbLeft == AKEYCODE_BUTTON_THUMBL);
static_assert(KeyCodeButtonThumbRight == AKEYCODE_BUTTON_THUMBR);
static_assert(KeyCodeButtonStart == AKEYCODE_BUTTON_START);
static_assert(KeyCodeButtonSelect == AKEYCODE_BUTTON_SELECT);
static_assert(KeyCodeButtonMode == AKEYCODE_BUTTON_MODE);
static_assert(KeyCodeEscape == AKEYCODE_ESCAPE);
static_assert(KeyCodeForwardDelete == AKEYCODE_FORWARD_DEL);
static_assert(KeyCodeCtrlLeft == AKEYCODE_CTRL_LEFT);
static_assert(KeyCodeCtrlRight == AKEYCODE_CTRL_RIGHT);
static_assert(KeyCodeCapsLock == AKEYCODE_CAPS_LOCK);
static_assert(KeyCodeMetaLeft == AKEYCODE_META_LEFT);
static_assert(KeyCodeMetaRight == AKEYCODE_META_RIGHT);
static_assert(KeyCodeBreak == AKEYCODE_BREAK);
static_assert(KeyCodeMoveHome == AKEYCODE_MOVE_HOME);
static_assert(KeyCodeMoveEnd == AKEYCODE_MOVE_END);
static_assert(KeyCodeInsert == AKEYCODE_INSERT);
static_assert(KeyCodeF1 == AKEYCODE_F1);
static_assert(KeyCodeF12 == AKEYCODE_F12);
static_assert(KeyCodeNumpad0 == AKEYCODE_NUMPAD_0);
static_assert(KeyCodeNumpad9 == AKEYCODE_NUMPAD_9);
static_assert(KeyCodeNumpadDivide == AKEYCODE_NUMPAD_DIVIDE);
static_assert(KeyCodeNumpadMultiply == AKEYCODE_NUMPAD_MULTIPLY);
static_assert(KeyCodeNumpadSubtract == AKEYCODE_NUMPAD_SUBTRACT);
static_assert(KeyCodeNumpadAdd == AKEYCODE_NUMPAD_ADD);
static_assert(KeyCodeNumpadDot == AKEYCODE_NUMPAD_DOT);
static_assert(KeyCodeNumpadEnter == AKEYCODE_NUMPAD_ENTER);

static_assert(EventTypeKey == AINPUT_EVENT_TYPE_KEY);
static_assert(EventTypeMotion == AINPUT_EVENT_TYPE_MOTION);

static_assert(SourceClassPointer == AINPUT_SOURCE_CLASS_POINTER);
static_assert(SourceKeyboard == AINPUT_SOURCE_KEYBOARD);
static_assert(SourceDpad == AINPUT_SOURCE_DPAD);
static_assert(SourceGamepad == AINPUT_SOURCE_GAMEPAD);
static_assert(SourceTouchscreen == AINPUT_SOURCE_TOUCHSCREEN);
static_assert(SourceMouse == AINPUT_SOURCE_MOUSE);
static_assert(SourceStylus == AINPUT_SOURCE_STYLUS);
static_assert(SourceTrackball == AINPUT_SOURCE_TRACKBALL);
static_assert(SourceTouchpad == AINPUT_SOURCE_TOUCHPAD);
static_assert(SourceJoystick == AINPUT_SOURCE_JOYSTICK);

static_assert(ActionDown == AMOTION_EVENT_ACTION_DOWN);
static_assert(ActionUp == AMOTION_EVENT_ACTION_UP);
static_assert(ActionMove == AMOTION_EVENT_ACTION_MOVE);
static_assert(ActionCancel == AMOTION_EVENT_ACTION_CANCEL);
static_assert(ActionOutside == AMOTION_EVENT_ACTION_OUTSIDE);
static_assert(ActionPointerDown == AMOTION_EVENT_ACTION_POINTER_DOWN);
static_assert(ActionPointerUp == AMOTION_EVENT_ACTION_POINTER_UP);
static_assert(ActionHoverMove == AMOTION_EVENT_ACTION_HOVER_MOVE);
static_assert(ActionScroll == AMOTION_EVENT_ACTION_SCROLL);
static_assert(ActionHoverEnter == AMOTION_EVENT_ACTION_HOVER_ENTER);
static_assert(ActionHoverExit == AMOTION_EVENT_ACTION_HOVER_EXIT);
static_assert(ActionButtonPress == AMOTION_EVENT_ACTION_BUTTON_PRESS);
static_assert(ActionButtonRelease == AMOTION_EVENT_ACTION_BUTTON_RELEASE);

static_assert(ButtonPrimary == AMOTION_EVENT_BUTTON_PRIMARY);
static_assert(ButtonSecondary == AMOTION_EVENT_BUTTON_SECONDARY);
static_assert(ButtonTertiary == AMOTION_EVENT_BUTTON_TERTIARY);
static_assert(ButtonBack == AMOTION_EVENT_BUTTON_BACK);
static_assert(ButtonForward == AMOTION_EVENT_BUTTON_FORWARD);

static_assert(KeyActionDown == AKEY_EVENT_ACTION_DOWN);
static_assert(KeyActionUp == AKEY_EVENT_ACTION_UP);
static_assert(ScanCodeDigit1 == KEY_1);
static_assert(ScanCodeQ == KEY_Q);
static_assert(ScanCodeA == KEY_A);
static_assert(ScanCodeBackslash == KEY_BACKSLASH);
static_assert(ScanCodeZ == KEY_Z);
static_assert(ScanCodeIsoExtra == KEY_102ND);

static_assert(MetaAltOn == AMETA_ALT_ON);
static_assert(MetaAltLeftOn == AMETA_ALT_LEFT_ON);
static_assert(MetaAltRightOn == AMETA_ALT_RIGHT_ON);

} // namespace rocks::platform::android
