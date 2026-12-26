#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 연출을 누구의 화면에 내는지다(UE EGameplayCueNotify_LocallyControlledPolicy —
// Docs/Design/Abilities 8.4절).
ROCKS_ENUM()
enum class CueViewer : uint8 {
    Everyone,
    // 이 컴퓨터의 플레이어가 그 Actor를 조종할 때만 낸다. 자기 총의 반동 같은 것이다.
    LocallyControlled,
    // 이 컴퓨터의 플레이어가 조종하지 않는 Actor일 때만 낸다.
    NotLocallyControlled,
};

} // namespace rocks
