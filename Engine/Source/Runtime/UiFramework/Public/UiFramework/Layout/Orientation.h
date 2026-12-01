#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 방향이다(UE EOrientation). Horizontal은 가로로 놓이는 것(가로 구분선은 세로 목록 안에 둔다).
enum class Orientation : uint8 {
    Horizontal,
    Vertical
};

} // namespace rocks::ui
