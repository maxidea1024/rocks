#pragma once

#include <Base/Types.h>

// Android 입력 이벤트의 상수다(NDK android/input.h·android/keycodes.h와 같은 값). NDK 헤더 없이
// 모든 플랫폼에서 변환 규칙을 컴파일하고 시험하려고 여기에
// 적는다(Docs/Design/TouchInput.ko.md 4.2절). 값이 NDK와 같은지는
// Private/Android/AndroidInputCodesCheck.cpp가 static_assert로 확인한다.
namespace rocks::platform::android {

// 키코드다(AKEYCODE_*).
inline constexpr int32 KeyCodeBack = 4;
inline constexpr int32 KeyCodeDigit0 = 7;
inline constexpr int32 KeyCodeDigit9 = 16;
inline constexpr int32 KeyCodeStar = 17;
inline constexpr int32 KeyCodePound = 18;
inline constexpr int32 KeyCodeDpadUp = 19;
inline constexpr int32 KeyCodeDpadDown = 20;
inline constexpr int32 KeyCodeDpadLeft = 21;
inline constexpr int32 KeyCodeDpadRight = 22;
inline constexpr int32 KeyCodeDpadCenter = 23;
inline constexpr int32 KeyCodeVolumeUp = 24;
inline constexpr int32 KeyCodeA = 29;
inline constexpr int32 KeyCodeZ = 54;
inline constexpr int32 KeyCodeComma = 55;
inline constexpr int32 KeyCodePeriod = 56;
inline constexpr int32 KeyCodeAltLeft = 57;
inline constexpr int32 KeyCodeAltRight = 58;
inline constexpr int32 KeyCodeShiftLeft = 59;
inline constexpr int32 KeyCodeShiftRight = 60;
inline constexpr int32 KeyCodeTab = 61;
inline constexpr int32 KeyCodeSpace = 62;
inline constexpr int32 KeyCodeEnter = 66;
inline constexpr int32 KeyCodeBackspace = 67;
inline constexpr int32 KeyCodeGrave = 68;
inline constexpr int32 KeyCodeMinus = 69;
inline constexpr int32 KeyCodeEquals = 70;
inline constexpr int32 KeyCodeLeftBracket = 71;
inline constexpr int32 KeyCodeRightBracket = 72;
inline constexpr int32 KeyCodeBackslash = 73;
inline constexpr int32 KeyCodeSemicolon = 74;
inline constexpr int32 KeyCodeApostrophe = 75;
inline constexpr int32 KeyCodeSlash = 76;
inline constexpr int32 KeyCodeAt = 77;
inline constexpr int32 KeyCodePlus = 81;
inline constexpr int32 KeyCodeMenu = 82;
inline constexpr int32 KeyCodePageUp = 92;
inline constexpr int32 KeyCodePageDown = 93;
inline constexpr int32 KeyCodeButtonA = 96;
inline constexpr int32 KeyCodeButtonB = 97;
inline constexpr int32 KeyCodeButtonC = 98;
inline constexpr int32 KeyCodeButtonX = 99;
inline constexpr int32 KeyCodeButtonY = 100;
inline constexpr int32 KeyCodeButtonZ = 101;
inline constexpr int32 KeyCodeButtonL1 = 102;
inline constexpr int32 KeyCodeButtonR1 = 103;
inline constexpr int32 KeyCodeButtonL2 = 104;
inline constexpr int32 KeyCodeButtonR2 = 105;
inline constexpr int32 KeyCodeButtonThumbLeft = 106;
inline constexpr int32 KeyCodeButtonThumbRight = 107;
inline constexpr int32 KeyCodeButtonStart = 108;
inline constexpr int32 KeyCodeButtonSelect = 109;
inline constexpr int32 KeyCodeButtonMode = 110;
inline constexpr int32 KeyCodeEscape = 111;
inline constexpr int32 KeyCodeForwardDelete = 112;
inline constexpr int32 KeyCodeCtrlLeft = 113;
inline constexpr int32 KeyCodeCtrlRight = 114;
inline constexpr int32 KeyCodeCapsLock = 115;
inline constexpr int32 KeyCodeMetaLeft = 117;
inline constexpr int32 KeyCodeMetaRight = 118;
inline constexpr int32 KeyCodeBreak = 121;
inline constexpr int32 KeyCodeMoveHome = 122;
inline constexpr int32 KeyCodeMoveEnd = 123;
inline constexpr int32 KeyCodeInsert = 124;
inline constexpr int32 KeyCodeF1 = 131;
inline constexpr int32 KeyCodeF12 = 142;
inline constexpr int32 KeyCodeNumpad0 = 144;
inline constexpr int32 KeyCodeNumpad9 = 153;
inline constexpr int32 KeyCodeNumpadDivide = 154;
inline constexpr int32 KeyCodeNumpadMultiply = 155;
inline constexpr int32 KeyCodeNumpadSubtract = 156;
inline constexpr int32 KeyCodeNumpadAdd = 157;
inline constexpr int32 KeyCodeNumpadDot = 158;
inline constexpr int32 KeyCodeNumpadEnter = 160;

// 이벤트 종류다(AINPUT_EVENT_TYPE_*).
inline constexpr int32 EventTypeKey = 1;
inline constexpr int32 EventTypeMotion = 2;

// 입력 소스다(AINPUT_SOURCE_*). 여러 비트의 묶음이라 전부 있어야 그 소스다.
inline constexpr int32 SourceClassPointer = 0x2;
inline constexpr int32 SourceKeyboard = 0x101;
inline constexpr int32 SourceDpad = 0x201;
inline constexpr int32 SourceGamepad = 0x401;
inline constexpr int32 SourceTouchscreen = 0x1002;
inline constexpr int32 SourceMouse = 0x2002;
inline constexpr int32 SourceStylus = 0x4002;
inline constexpr int32 SourceTrackball = 0x10004;
inline constexpr int32 SourceTouchpad = 0x100008;
inline constexpr int32 SourceJoystick = 0x1000010;

// 모션 동작이다(AMOTION_EVENT_ACTION_* — 포인터 번호 비트를 뺀 값).
inline constexpr int32 ActionDown = 0;
inline constexpr int32 ActionUp = 1;
inline constexpr int32 ActionMove = 2;
inline constexpr int32 ActionCancel = 3;
inline constexpr int32 ActionOutside = 4;
inline constexpr int32 ActionPointerDown = 5;
inline constexpr int32 ActionPointerUp = 6;
inline constexpr int32 ActionHoverMove = 7;
inline constexpr int32 ActionScroll = 8;
inline constexpr int32 ActionHoverEnter = 9;
inline constexpr int32 ActionHoverExit = 10;
inline constexpr int32 ActionButtonPress = 11;
inline constexpr int32 ActionButtonRelease = 12;

// 마우스 버튼 상태 비트다(AMOTION_EVENT_BUTTON_*).
inline constexpr int32 ButtonPrimary = 0x1;
inline constexpr int32 ButtonSecondary = 0x2;
inline constexpr int32 ButtonTertiary = 0x4;
inline constexpr int32 ButtonBack = 0x8;
inline constexpr int32 ButtonForward = 0x10;

// 키 동작이다(AKEY_EVENT_ACTION_*).
inline constexpr int32 KeyActionDown = 0;
inline constexpr int32 KeyActionUp = 1;

// 스캔 코드다(linux/input-event-codes.h KEY_*). 문자 자리의 줄마다 첫 키만 적는다. 줄 안의 값은
// 자판 왼쪽부터 하나씩 는다.
inline constexpr int32 ScanCodeDigit1 = 2;
inline constexpr int32 ScanCodeQ = 16;
inline constexpr int32 ScanCodeA = 30;
inline constexpr int32 ScanCodeBackslash = 43;
inline constexpr int32 ScanCodeZ = 44;
// ISO 자판에서 Z 왼쪽에 하나 더 있는 키다.
inline constexpr int32 ScanCodeIsoExtra = 86;

// 키 이벤트의 Alt 상태 비트다(AMETA_ALT_*). MetaAltOn은 어느 쪽이든 눌렸을 때다.
inline constexpr int32 MetaAltOn = 0x02;
inline constexpr int32 MetaAltLeftOn = 0x10;
inline constexpr int32 MetaAltRightOn = 0x20;

// 손바닥 등으로 판정되어 취소된 포인터의 뗌이다(MotionEvent.FLAG_CANCELED, API 33). NDK r29의
// android/input.h에는 이름이 없다.
inline constexpr int32 MotionFlagCanceled = 0x20;

// KeyCharacterMap.get이 결합 악센트에 붙이는 비트다(KeyCharacterMap.COMBINING_ACCENT). 나머지
// 비트가 악센트 문자다.
inline constexpr uint32 CombiningAccentBit = 0x80000000u;

} // namespace rocks::platform::android
