#pragma once

#include <Base/Types.h>

// md4c 할당 hook의 시험 주입 상태다(Docs/Design/UiToolkit 28.1절 — MarkdownTestAccess.h가 정한다).
namespace rocks::ui::detail {

// 이 스레드에서 남은 성공 할당 수다. MaxSize면 주입이 꺼져 있다. thread_local은 공유 라이브러리
// 경계로 export할 수 없으므로 다른 모듈(Modular의 시험 호스트)은 이 함수로 닿는다(PlatformBase
// ThisThreadVirtualMemoryFaults와 같다).
ROCKS_UIFRAMEWORK_API usize& ThisThreadMd4cAllocationsLeft() noexcept;

} // namespace rocks::ui::detail
