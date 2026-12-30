#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// sprite가 바라보는 방향이다(UE ENiagaraSpriteFacingMode — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeSpriteFacing : uint8 {
    // 카메라 원점을 보고 up은 카메라 up에 맞춘다.
    FaceCamera = 0,
    // 카메라 평면과 나란하다.
    FaceCameraPlane = 1,
    // Particles.SpriteFacing 방향을 본다(속성이 없으면 FaceCamera).
    CustomFacingVector = 2,
    // 카메라 위치를 보고 up은 (0, 0, 1)이다(카메라 회전에 덜 흔들림).
    FaceCameraPosition = 3,
    // 거리에 따라 FaceCamera와 FaceCameraPosition을 섞는다.
    FaceCameraDistanceBlend = 4,
    // SpriteFacing binding이 유효하면 CustomFacingVector, 아니면 FaceCamera다.
    Automatic = 5,
};

} // namespace rocks
