#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기하 거리를 재는 축이다(UE FAIDistanceType — Docs/Design/AiRuntime 8.13절). IsAtLocation
// decorator가 경로 판정을 쓰지 않을 때 고른다.
ROCKS_ENUM()
enum class AiDistanceType : uint8 {
    // 3D 거리다.
    Distance3D,
    // XY 평면 거리다.
    Distance2D,
    // Z 차이다.
    DistanceZ
};

} // namespace rocks
