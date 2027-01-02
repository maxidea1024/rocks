#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 누른 뒤 이만큼(px) 움직이면 끌기로 본다(UE FSlateApplication DragTriggerDistance 5).
inline constexpr float PointerDragThreshold = 5.0f;
// 터치로 누른 뒤 이만큼(px) 움직이면 끌기로 본다(UE 비데스크톱 최솟값 10 — Docs/Design/UiToolkit
// 29.1절, 입력 종류별 문턱).
inline constexpr float TouchDragThreshold = 10.0f;
// 휠 한 칸의 스크롤 거리(px)다. 스크롤 영역·목록·타일·메뉴가 모두 같다(UE GlobalScrollAmount —
// SlateCoreClasses.cpp).
inline constexpr float WheelScrollStep = 32.0f;

} // namespace rocks::ui
