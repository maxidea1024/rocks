#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 잡은 수치의 무엇을 읽는지다(UE EAttributeBasedFloatCalculationType — Docs/Design/Abilities
// 3.3절).
ROCKS_ENUM(ScriptType)
enum class AttributeCaptureValue : uint8 {
    // 살아 있는 변경을 모두 더한 값이다.
    Current,
    // 바탕값이다.
    Base,
    // 살아 있는 변경이 더한 몫이다(지금 값 − 바탕값).
    Bonus,
    // 정한 단계까지만 더한 값이다.
    UpToChannel,
};

} // namespace rocks
