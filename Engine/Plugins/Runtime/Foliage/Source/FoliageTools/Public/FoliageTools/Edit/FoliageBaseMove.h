#pragma once

#include <Core/Math/Transform.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

// 움직인 바닥 하나다(FoliageBaseEdit::Move). 식생은 칸에 저장된 변환에서 after까지의 차이만큼
// 옮겨진다.
struct FoliageBaseMove {
    // 칸의 바닥 표의 줄이다.
    FoliageRowKey row;
    // 바닥 컴포넌트의 지금 월드 변환이다.
    Transform after;
    // 참이면 식생은 그대로 두고 저장된 변환만 고친다. 칸도 함께 옮겨져 식생이 이미 따라온 때다.
    bool keepsPlants = false;
};

} // namespace rocks
