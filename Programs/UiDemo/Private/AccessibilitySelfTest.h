#pragma once

#include "Gallery/GalleryWindow.h"

#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::ui {

// 화면 판독기처럼 다른 스레드의 OS 접근성 클라이언트로 갤러리 창을 읽고 조작한다(Docs/Design/
// UiToolkit 53.14.7절 — `--accessibility-check`). windows에는 숨긴 갤러리 창 primary가 Widgets 탭을
// 연 채 들어 있어야 한다. 이 함수가 창 루프(Step)를 대신 돌린다. 통과하면 0, 아니면
// AccessibilityCheckExitCode이고 막힌 단계는 Error 로그에 남는다. 접근성 backend가 없는 플랫폼도
// 실패다.
inline constexpr int AccessibilityCheckExitCode = 18;
int VerifyAccessibility(Allocator& allocator, UiWindowSet& windows, UiWindow& primary,
                        gallery::GalleryWindow& gallery) noexcept;

} // namespace rocks::ui
