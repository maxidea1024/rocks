#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 대상에 같은 효과가 이미 있을 때 쌓는 방법이다(UE EGameplayEffectStackingType —
// Docs/Design/Abilities 4.3절).
ROCKS_ENUM(ScriptType)
enum class EffectStacking : uint8 {
    // 쌓지 않고 따로 붙는다.
    None,
    // 원본마다 따로 쌓는다.
    BySource,
    // 누가 걸었든 대상에 하나로 쌓는다.
    ByTarget,
};

} // namespace rocks
