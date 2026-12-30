#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 규모 판정으로 컬링될 때의 처리다(UE ENiagaraCullReaction 5값과 같은 순서, 11.3절).
ROCKS_ENUM()
enum class PlumeCullReaction : uint8 {
    // 비활성하고 입자는 수명대로 죽게 둔다. 다시 켜지지 않는다(UE Deactivate).
    Kill = 0,
    // 비활성하고 입자를 곧바로 지운다. 다시 켜지지 않는다(UE DeactivateImmediate — 기본).
    KillAndClear = 1,
    // 비활성하고 판정을 다시 통과하면 켠다(UE DeactivateResume).
    Asleep = 2,
    // 입자를 지우고 비활성하며 판정을 다시 통과하면 켠다(UE DeactivateImmediateResume).
    AsleepAndClear = 3,
    // 상태를 둔 채 멈추고 판정을 다시 통과하면 이어 간다(UE PauseResume).
    Pause = 4,
};

} // namespace rocks
