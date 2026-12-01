#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 알림 상자 종류다(UE EMessageStyle — Warning·Error, Info는 Rocks 추가 — Docs/Design/UiToolkit
// 31.3절).
enum class NoticeKind : uint8 {
    Warning,
    Error,
    Info
};

} // namespace rocks::ui
