#pragma once

#include <Base/Types.h>

namespace rocks {

// FoliageInstanceEdit::SnapToGround의 결과다. 까닭마다의 수는 식생 모드가 사람에게 알린다.
struct FoliageSnapOutcome {
    usize snapped = 0;
    // 아래에서 면을 찾지 못해 그대로 둔 수다.
    usize missed = 0;
    // 종류의 규칙을 받지 못해 그대로 둔 수다. 에셋을 아직 읽는 중인 종류가 그렇다.
    usize waitingForType = 0;
};

} // namespace rocks
