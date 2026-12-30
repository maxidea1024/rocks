#pragma once

#include <Base/Types.h>

namespace rocks {

// 게임 viewport 크기(픽셀)의 UI 배율이다(UE UUserInterfaceSettings::GetDPIScaleBasedOnSize의 기본
// 설정 — Docs/Design/UiToolkit 51.5절 "Sandbox HUD"). 규칙은 짧은 변(UIScaleRule=ShortestSide)이고
// 곡선은 (480, 0.444)·(720, 0.666)·(1080, 1.0)·(8640, 8.0) 사이 선형, 양 끝 밖은 끝값이다
// (BaseEngine.ini 1474–1475행). 호스트는 GameViewportUi::Resize의 배율로 넘긴다.
//
// 사용 예:
//   (void)viewport.Resize(width, height, GameViewportDpiScale(width, height));
//
// 0 크기는 첫 키 값(0.444)이다(Resize가 0 크기를 따로 거절한다).
ROCKS_UIWORLD_API float GameViewportDpiScale(uint32 width, uint32 height) noexcept;

} // namespace rocks
