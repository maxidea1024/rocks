#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메시 pivot offset의 공간이다(UE ENiagaraMeshPivotOffsetSpace —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeMeshPivotOffsetSpace : uint8 {
    // 메시 local 공간이다(기본).
    Mesh = 0,
    // 이미터가 local 공간이면 이미터 local, 아니면 세계 공간이다.
    Simulation = 1,
    // 세계 공간이다.
    World = 2,
    // 이미터 local 공간이다.
    Local = 3,
};

} // namespace rocks
