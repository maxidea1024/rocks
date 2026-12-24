#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// sprite의 up 축을 정하는 방식이다(UE ENiagaraSpriteAlignment — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeSpriteAlignment : uint8 {
    // SpriteRotation과 facing만 본다.
    Unaligned = 0,
    // up 축이 Particles.Velocity 방향이다.
    VelocityAligned = 1,
    // up 축이 Particles.SpriteAlignment 방향이다(속성이 없으면 Unaligned).
    CustomAlignment = 2,
    // SpriteAlignment binding이 유효하면 CustomAlignment, 아니면 Unaligned다.
    Automatic = 3,
};

} // namespace rocks
