#pragma once

#include "ChromiumApi.h"

#include <Input/InputTypes.h>
#include <WebBrowser/BrowserTypes.h>

// 엔진 입력을 CEF 입력으로 바꾸는 표다.
namespace rocks::web {

// Windows 가상 키 코드다(Chromium이 모든 플랫폼에서 쓴다). 모르는 키는 0이다.
int32 ChromiumKeyCode(input::Key key) noexcept;

uint32 ChromiumModifiers(const BrowserModifiers& modifiers) noexcept;

// 눌려 있는 버튼 비트 집합(BrowserPointer::heldButtons)의 CEF 표시다.
uint32 ChromiumButtons(uint8 heldButtons) noexcept;

// 좌우 구별·숫자판 표시다.
uint32 ChromiumKeyLocation(input::Key key) noexcept;

} // namespace rocks::web
