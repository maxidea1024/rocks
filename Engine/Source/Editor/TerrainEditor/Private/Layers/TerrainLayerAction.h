#pragma once

#include <Base/Types.h>

namespace rocks {

// 지금 도구로 누르면 그 layer에 하는 일이다(Docs/Design/Terrain 8.10.5절 — UE
// ELandscapeTargetLayerActionType). Target Layers의 줄이 작은 그림으로 보인다.
enum class TerrainLayerAction : uint8 {
    // 건드리지 않는다.
    None,
    // 도구의 보통 방향이다(올림, 칠함).
    Regular,
    // 반대 방향이다(내림, 지움).
    Inverse
};

} // namespace rocks
