#pragma once

#include <UiCore/Element.h>
#include <UiCore/WindowAttentionService.h>

namespace rocks::ui {

// element가 붙은 창의 제목 막대를 반짝인다(UE SWindow::FlashWindow — Docs/Design/UiToolkit
// 39.1절). 창 주의 서비스가 없으면(트리 밖·헤드리스 — 창 호스트가 달지 않음) NotReady, 그 밖은
// WindowAttentionService::FlashTitleBar와 같다(직접 그린 제목 막대가 없으면 NotFound).
//
// 사용 예(단추 콜백):
//   if (auto flashed = FlashWindow(*button); !flashed) { Log::Warning(...); }
ROCKS_UIFRAMEWORK_API Result<void> FlashWindow(const Element& element) noexcept;

// element가 붙은 창의 OS 작업 표시줄로 주의를 끈다(UE SWindow::DrawAttention). 서비스가 없으면
// NotReady, 지원하지 않는 플랫폼은 Unsupported다.
ROCKS_UIFRAMEWORK_API Result<void> DrawWindowAttention(const Element& element,
                                                       WindowAttentionRequest request) noexcept;

} // namespace rocks::ui
