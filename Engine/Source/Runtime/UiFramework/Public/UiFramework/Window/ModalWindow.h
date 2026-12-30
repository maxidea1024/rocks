#pragma once

#include <UiCore/Element.h>
#include <UiCore/ModalWindowService.h>

namespace rocks::ui {

// element가 붙은 창을 owner로 모달 창을 연다(UE FSlateApplication::AddModalWindow — Docs/Design/
// UiToolkit 41.3절). 모달 서비스가 없으면(트리 밖·헤드리스 — 창 호스트가 달지 않음) NotReady, 그
// 밖은 ModalWindowService::OpenModal과 같다. 결과는 콜백으로 받는다(차단 대기 없음).
//
// 사용 예(단추 콜백):
//   auto opened = OpenModalWindow(*button, {.title = Loc("Game.Confirm", "Confirm")}, content);
//   if (!opened) { Log::Warning(...); }
ROCKS_UIFRAMEWORK_API Result<ModalWindowId>
OpenModalWindow(const Element& element, ModalWindowRequest&& request,
                const SharedPtr<Element>& content) noexcept;

// element가 붙은 창의 서비스로 모달 창을 닫는다. 서비스가 없으면 NotReady, 그 창이 없으면
// NotFound다.
ROCKS_UIFRAMEWORK_API Result<void> CloseModalWindow(const Element& element,
                                                    ModalWindowId id) noexcept;

} // namespace rocks::ui
