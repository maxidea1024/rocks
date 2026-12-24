#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메시 고정 축의 공간이다(UE ENiagaraMeshLockedAxisSpace —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeMeshLockedAxisSpace : uint8 {
    // 이미터가 local 공간이면 이미터 local, 아니면 세계 공간이다.
    Simulation = 0,
    // 세계 공간이다.
    World = 1,
    // 이미터 local 공간이다.
    Local = 2,
};

} // namespace rocks
