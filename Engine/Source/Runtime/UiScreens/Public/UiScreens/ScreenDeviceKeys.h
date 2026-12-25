#pragma once

#include <Core/Containers/Span.h>
#include <InputActions/InputKey.h>
#include <UiScreens/ScreenInputDevice.h>

namespace rocks::ui {

// 입력 장치와 key의 짝 규칙이다(UE CommonUI::IsKeyValidForInputType·GetFirstKeyForInputType —
// Docs/Design/UiToolkit 51.7절 "UG3b2 구현 세부" 2항). 동작 표시 자료 모으기와 동작 아이콘 위젯이
// 지금 장치에 보일 key를 고를 때 쓴다.
//
// 사용 예:
//   const input::InputKey key = FirstKeyForScreenDevice(info.keys, device->Device());
//   if (key.kind == input::InputKeyKind::None) { /* 이 장치에는 key가 없다 — 아이콘을 접는다 */ }

// key가 그 장치의 key인지다. 유효하지 않은 key는 거짓이다. 키보드·마우스는 터치·제스처도 패드도
// 아닌 key, 패드는 패드 버튼·축, Touch는 터치와 제스처 key다. 범위 밖 장치 값은 거짓이다.
ROCKS_UISCREENS_API bool IsKeyForScreenDevice(input::InputKey key,
                                              ScreenInputDevice device) noexcept;

// keys에서 그 장치의 첫 key다(순서는 부르는 쪽 — 보통 바인딩 순서). 없으면 빈
// key(InputKeyKind::None)다.
ROCKS_UISCREENS_API input::InputKey FirstKeyForScreenDevice(Span<const input::InputKey> keys,
                                                            ScreenInputDevice device) noexcept;

// 화면 라우터가 뒤로로 받는 key인지다(Escape·모바일 뒤로 Key::Back·패드 East — UE Escape·
// Android_Back·Virtual_Gamepad_Back).
ROCKS_UISCREENS_API bool IsScreenBackKey(input::InputKey key) noexcept;

// 그 장치에서 화면 뒤로 항목에 보일 key다(키보드·마우스 Escape, 패드 East, Touch Key::Back). 범위
// 밖 장치 값은 빈 key다.
ROCKS_UISCREENS_API input::InputKey ScreenBackKeyFor(ScreenInputDevice device) noexcept;

} // namespace rocks::ui
