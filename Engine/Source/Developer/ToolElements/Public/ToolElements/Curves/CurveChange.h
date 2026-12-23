#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 곡선 편집 호출의 뜻이다(Docs/Design/UiToolkit 53.12.3절 — UE EPropertyChangeType).
enum class CurveChange : uint8 {
    // 끌기 중이다. 곧 다른 값이 온다.
    Interactive,
    // 편집의 마지막 값이다.
    Final,
};

} // namespace rocks::ui
