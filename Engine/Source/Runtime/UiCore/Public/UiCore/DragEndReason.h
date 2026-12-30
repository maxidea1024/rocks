#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 끌기가 끝난 이유다(Docs/Design/UiToolkit 29.2절 — DragOperation::OnDropped).
enum class DragEndReason : uint8 {
    // 놓았고 놓을 곳이 OnDrop에서 처리했다.
    Dropped,
    // 놓았지만 아무도 처리하지 않았다(놓을 곳 밖·창 밖 놓기 포함).
    NotHandled,
    // 놓지 않고 끝났다(Escape·입력 끊김·창 비활성·루트 교체·Shutdown·장식 층 닫힘).
    Cancelled
};

} // namespace rocks::ui
