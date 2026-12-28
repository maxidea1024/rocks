#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 영역 상자를 지형의 어느 간격에 맞추는가다(Docs/Design/Terrain 8.9.7절 — UE
// ELandscapeGizmoSnapType, 값도 같다).
ROCKS_ENUM()
enum class TerrainRegionSnap : uint8 {
    // 맞추지 않는다.
    None ROCKS_ENUMERATOR(DisplayName = "None") = 0,
    // component의 경계에 맞춘다.
    Component ROCKS_ENUMERATOR(DisplayName = "Component") = 1,
    // 정점에 맞춘다.
    Vertex ROCKS_ENUMERATOR(DisplayName = "Vertex") = 2
};

} // namespace rocks
