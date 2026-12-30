#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시스템 시작 전 미리 돌리는 시간이다(UE WarmupTime·WarmupTickCount·WarmupTickDelta). tickCount ×
// tickDelta = time이 되도록 편집기가 맞춘다.
ROCKS_STRUCT()
struct PlumeWarmup {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() float time = 0.0f;
    ROCKS_PROPERTY() int32 tickCount = 0;
    // UE 기본 1/15초다.
    ROCKS_PROPERTY() float tickDelta = 1.0f / 15.0f;
};

} // namespace rocks
