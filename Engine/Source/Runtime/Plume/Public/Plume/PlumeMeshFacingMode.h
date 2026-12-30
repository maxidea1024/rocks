#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메시 입자가 바라보는 방향이다(UE ENiagaraMeshFacingMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeMeshFacingMode : uint8 {
    // 카메라를 보지 않는다. 메시 X축을 입자 X축(입자 변환 뒤)에 맞춘다.
    Default = 0,
    // 메시 X축을 Particles.Velocity에 맞춘다.
    Velocity = 1,
    // 메시 X축이 카메라 위치를 본다.
    CameraPosition = 2,
    // 메시 X축이 카메라 view 평면의 가장 가까운 점을 본다.
    CameraPlane = 3,
};

} // namespace rocks
