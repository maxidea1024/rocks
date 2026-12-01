#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// flame chart 행 높이 모드다(UE TimingViewLayout.h 16–23 — Normal 14 + 간격 2, Compact 4 + 1).
enum class FlameLayout : uint8 {
    Normal,
    Compact
};

} // namespace rocks::ui
