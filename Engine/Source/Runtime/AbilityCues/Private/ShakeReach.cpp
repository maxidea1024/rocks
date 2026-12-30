#include "ShakeReach.h"

#include <Gameplay/Camera/CameraDirector.h>

namespace rocks::detail {

double ShakeReach::ScaleAt(double distance) const noexcept {
    return inner <= 0.0 && outer <= 0.0
               ? 1.0
               : CameraDirector::CalcRadialShakeScale(distance, inner, outer, falloff);
}

} // namespace rocks::detail
