#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// LWC tile을 옮길 때의 처리다(UE ENiagaraLwcTileUpdateMode, 5.5절).
ROCKS_ENUM()
enum class PlumeLwcTileUpdateMode : uint8 {
    // 정한 tile 수 이상 움직이면 시뮬레이션을 처음부터 다시 한다.
    ResetSimulation = 0,
    // position 속성을 tile 차만큼 옮긴다.
    Rebase = 1,
    // Rebase하다가 더 큰 tile 수를 넘으면 다시 시작한다.
    RebaseOrResetSimulation = 2,
};

} // namespace rocks
