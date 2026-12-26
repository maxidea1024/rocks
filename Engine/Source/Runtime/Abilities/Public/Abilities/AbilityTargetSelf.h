#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 거르기가 자신을 다루는 법이다(UE ETargetDataFilterSelf — Docs/Design/Abilities 7.3절). 자신은
// 능력의 몸 Actor다.
ROCKS_ENUM(ScriptType)
enum class AbilityTargetSelf : uint8 {
    // 가리지 않는다.
    Any,
    // 자신만 남긴다.
    OnlySelf,
    // 자신을 뺀다.
    ExceptSelf,
};

} // namespace rocks
