#pragma once

#include <Input/InputTypes.h>

// Android 입력 이벤트의 갈래와 키를 정하는 순수 함수다(Docs/Design/TouchInput.ko.md 4.2절). NDK
// 헤더 없이 값만 받아 모든 플랫폼에서 컴파일하고 EngineTests로 시험한다. Android 창이
// AInputEvent에서 종류·소스·키코드를 꺼내 넘긴다. 상수는 AndroidInputCodes.h다.
namespace rocks::platform::android {

// 이벤트 하나가 갈 곳이다.
enum class EventRoute : uint8 {
    // 처리하지 않는다. OS가 받는다.
    Unhandled,
    // 소비하고 버린다(OS가 마우스 버튼으로 한 번 더 만든 키).
    Discard,
    // 키보드 키와 문자다.
    Key,
    // 패드 버튼이다. 패드 버튼이 아닌 키코드는 Key처럼 다룬다.
    GamepadKey,
    // 패드 축이다.
    GamepadAxes,
    Mouse,
    Touch
};

// eventType(AInputEvent_getType)과 source(AInputEvent_getSource)로 갈래를 고른다. 모르는 종류와
// 화면 자리가 없는 모션 소스(터치 패드·트랙볼)는 Unhandled다.
ROCKS_PLATFORMWINDOW_API EventRoute RouteEvent(int32 eventType, int32 source) noexcept;

// 키코드(AKEYCODE_*)를 물리 자리가 같은 input::Key로 바꾼다. 테이블에 없으면(볼륨·전원·패드 버튼)
// Key::None이다.
ROCKS_PLATFORMWINDOW_API input::Key KeyFromKeyCode(int32 code) noexcept;

// 키 이벤트의 물리 자리다. 문자 자리의 키(문자·숫자·문장 부호)는 언어 자판이 code를 바꾸므로
// scanCode(AKeyEvent_getScanCode — Linux KEY_*)로 정한다. scanCode가 문자 자리가 아니거나(0 포함)
// code가 문자 키가 아니면 KeyFromKeyCode(code)다. 자리에 맞는 Key가 없으면 Key::None이다.
//
// 사용 예:
//   // 독일어 자판의 US Y 자리: OS는 Z라고 알린다.
//   KeyFromEvent(AKEYCODE_Z, KEY_Y) == input::Key::Y
ROCKS_PLATFORMWINDOW_API input::Key KeyFromEvent(int32 code, int32 scanCode) noexcept;

// 압력을 0–1로 자른다(장치 단위가 1을 넘을 수 있다). NaN은 0이다.
ROCKS_PLATFORMWINDOW_API float ClampPressure(float pressure) noexcept;

} // namespace rocks::platform::android
