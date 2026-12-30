#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 크기를 셈할 때 어느 쪽의 수치를 읽는지다(UE EGameplayEffectAttributeCaptureSource —
// Docs/Design/Abilities 3.3절).
ROCKS_ENUM(ScriptType)
enum class AttributeCaptureSide : uint8 {
    // 효과를 쓴 쪽이다.
    Source,
    // 효과를 받는 쪽이다.
    Target,
};

} // namespace rocks
