#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표의 규칙이 재는 것이다(Docs/Design/MotionWarping 2.4절). 거리는 cm, 각은 0–180도다.
ROCKS_ENUM(ScriptType)
enum class MotionWarpMeasure : uint8 {
    Distance = 0,
    // 위의 방향을 뺀 거리다.
    HorizontalDistance = 1,
    // 위의 방향으로 잰 거리다. 위와 아래를 가리지 않는다.
    Height = 2,
    // Actor의 앞 방향과 재는 자리를 향하는 방향 사이의 각이다.
    Angle = 3,
    // 두 방향에서 위의 성분을 뺀 각이다.
    HorizontalAngle = 4
};

} // namespace rocks
