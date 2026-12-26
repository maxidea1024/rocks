#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// RepeatTask가 부르는 한 번이다.
ROCKS_STRUCT(ScriptType)
struct RepeatStep {
    ROCKS_GENERATED_BODY()

    // 0부터 센다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 index = 0;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool isLast = false;
};

} // namespace rocks
