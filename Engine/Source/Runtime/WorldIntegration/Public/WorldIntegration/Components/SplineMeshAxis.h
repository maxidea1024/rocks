#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 휘는 메시가 곡선을 따라 나아가는 메시 축이다(UE ESplineMeshAxis — 값 순서 그대로,
// Docs/Design/EngineRuntime 46.3절 5).
ROCKS_ENUM()
enum class SplineMeshAxis : uint8 {
    X = 0,
    Y = 1,
    Z = 2
};

} // namespace rocks
