#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// cutout 외곽의 정점 수다(UE ESubUVBoundingVertexCount — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeCutoutVertexCount : uint8 {
    // 정점 넷이다.
    Four = 0,
    // 정점 여덟이다(빈 곳이 많은 큰 sprite에 맞음).
    Eight = 1,
};

} // namespace rocks
