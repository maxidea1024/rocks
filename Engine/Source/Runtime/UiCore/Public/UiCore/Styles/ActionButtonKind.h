#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 동작 버튼 종류다(UE EActionButtonType — Docs/Design/UiToolkit 31.4절).
enum class ActionButtonKind : uint8 {
    Default,
    Primary,
    // "+ Add" 모양(Plus 아이콘 AccentGreen — UE SPositiveActionButton).
    Positive,
    // 경고·오류 아이콘(UE SNegativeActionButton Warning·Error).
    NegativeWarning,
    NegativeError,
    // 바탕 없는 단순 버튼(UE SSimpleButton·SimpleComboButton).
    Simple
};

} // namespace rocks::ui
