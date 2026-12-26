#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 쌓인 효과의 기간이 끝날 때 하는 일이다(UE EGameplayEffectStackingExpirationPolicy —
// Docs/Design/Abilities 4.4절).
ROCKS_ENUM(ScriptType)
enum class EffectStackExpiration : uint8 {
    // 모두 지운다.
    Clear,
    // 하나를 빼고 기간을 다시 센다.
    RemoveOneAndRefresh,
    // 빼지 않고 기간만 다시 센다. 게임이 끝남 알림에서 스스로 지울 때 쓴다.
    Refresh,
};

} // namespace rocks
