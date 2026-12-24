#pragma once

#include <Input/InputTypes.h>

// 글자를 고치는 요소가 키와 Text 사건을 가르는 규칙이다(Docs/Design/UiToolkit 22.4절).
//
// 사용 예(OnKeyEvent):
//   if (event.type == InputEventType::Text && IsTypedCodePoint(event.codePoint)) { ...넣는다... }
//   if (event.type == InputEventType::KeyDown && !control && !alt && KeyTypesText(event.key)) {
//       return KeyReply::Handled();   // 곧 Text로 온다. 위 요소의 단축키가 받지 않게 삼킨다
//   }
namespace rocks::ui {

// 수식키 없이(Shift는 괜찮다) 누르면 뒤따라 Text 사건으로 글자를 만드는 키인지다(UE
// FKeyEvent::GetCharacter가 0이 아닌 키). Tab·Enter·Escape는 제 처리가 있어 아니다.
ROCKS_UIFRAMEWORK_API bool KeyTypesText(input::Key key) noexcept;

// Text 사건의 코드 포인트를 글자로 넣는지다. 플랫폼은 Enter·Backspace의 제어 문자(U+0000–U+001F,
// U+007F)도 보내므로 뺀다.
ROCKS_UIFRAMEWORK_API bool IsTypedCodePoint(uint32 codePoint) noexcept;

} // namespace rocks::ui
