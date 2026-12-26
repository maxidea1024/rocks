#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>

namespace rocks {

// World의 소리를 듣는 자리다(Docs/Design/AudioSystem 3.64절, UE FListener). 좌표는 UE와 같다(cm, +X
// 전방).
struct AudioListenerPlace {
    Vec3d position;
    Quatd rotation = Quatd::Identity();
    // 거리를 재는 자리다. 비면 position이다.
    Optional<Vec3d> attenuationPosition;

    const Vec3d& DistancePosition() const noexcept {
        return attenuationPosition ? *attenuationPosition : position;
    }
};

} // namespace rocks
