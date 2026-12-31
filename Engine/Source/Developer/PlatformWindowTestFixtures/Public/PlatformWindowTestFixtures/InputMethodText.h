#pragma once

#include <Core/Result.h>
#include <PlatformWindow/Window.h>

namespace rocks::platform::testing {

// OS 입력기가 창에 보내는 글자를 흉내 낸다. 실제 입력기와 같은 창 콜백(macOS NSTextInputClient의
// setMarkedText·insertText)을 메인 스레드에서 부른다. 창이 숨어 있거나 초점이 없어도 된다. 글자는
// Window::ActivateTextInput으로 켠 문맥의 기록이 되고, 다음 PumpEvents가 그 마커
// (InputEventType::TextInputMethod)를 넘긴다. text는 NUL로 끝나는 UTF-16이다.
//
// 오류: 이 함수가 없는 플랫폼은 Unsupported다(지금은 macOS만 있다).
//
// 사용 예:
//   window.ActivateTextInput(client);
//   (void)ComposeInputMethodText(window, u"ㅎ");   // 조합 중인 글자
//   (void)CommitInputMethodText(window, u"한");    // 확정
//   window.PumpEvents(queue);                      // 마커 둘
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<void>
ComposeInputMethodText(Window& window, const char16_t* text) noexcept;
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<void>
CommitInputMethodText(Window& window, const char16_t* text) noexcept;

} // namespace rocks::platform::testing
