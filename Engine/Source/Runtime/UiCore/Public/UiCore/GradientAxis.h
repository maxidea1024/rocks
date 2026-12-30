#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 그라데이션 축이다(Docs/Design/UiToolkit 25.2절 — UE EOrientation으로 고르는 MakeGradient 방향).
// None은 단색이다. Horizontal은 왼쪽 → 오른쪽, Vertical은 위 → 아래로 색이 바뀐다.
enum class GradientAxis : uint8 {
    None,
    Horizontal,
    Vertical
};

} // namespace rocks::ui
