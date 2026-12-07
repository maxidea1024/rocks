#pragma once

#include <Input/InputEvent.h>

// iOS 입력 변환의 순수 함수다(Docs/Design/IosPlatform.ko.md 6.3·6.4절). UIKit 없이 도는 C++라 모든
// 플랫폼에서 컴파일하고 EngineTests로 시험한다. iOS backend(Private/IOS)가 UITouch·UIKey 값을 꺼내
// 이 함수들에 넘긴다.
namespace rocks::platform::ios {

// UIKey.keyCode(USB HID Keyboard/Keypad page 0x07 usage — 물리 위치)를 input::Key로 바꾼다. Windows
// 스캔코드·macOS kVK 표와 같은 물리 배치 의미다. 표에 없는 usage(F13 이상·국제 키·미디어 키 등)는
// Key::None이다.
ROCKS_PLATFORMWINDOW_API input::Key KeyFromHidUsage(uint32 usage) noexcept;

// client 영역 픽셀 좌표(좌상단 원점)다.
struct PixelPoint {
    float x = 0.0f;
    float y = 0.0f;
};

// view 좌표(점, UIKit은 좌상단 원점)를 client 픽셀로 바꾼다. scale은 view의 contentScaleFactor다.
ROCKS_PLATFORMWINDOW_API PixelPoint ViewPointToPixels(double x, double y, double scale) noexcept;

// 점 크기를 픽셀로 바꾼다(반올림, 음수는 0). view 크기에 쓴다.
ROCKS_PLATFORMWINDOW_API uint32 PointsToPixels(double points, double scale) noexcept;

// 터치 압력이다. forceAvailable(traitCollection.forceTouchCapability가 Available)이고 maximum이
// 0보다 크면 force / maximum을 0–1로 자른 값과 hasForce true, 아니면 0과 false다(가짜 값을 만들지
// 않는다 — TouchInput 3.1절).
ROCKS_PLATFORMWINDOW_API float TouchPressure(double force, double maximum, bool forceAvailable,
                                             bool& hasForce) noexcept;

// [UIKey characters]의 code point를 Text 이벤트로 넣을지다. 제어 문자(0x20 미만·0x7F)와 함수 키
// 사적 영역(U+F700–U+F8FF, UIKeyInputUpArrow 등)은 키 이벤트로만 처리하므로 뺀다.
ROCKS_PLATFORMWINDOW_API bool IsTextCodePoint(uint32 codePoint) noexcept;

} // namespace rocks::platform::ios
