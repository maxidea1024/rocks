#include "FullBodyIkWork.h"

namespace rocks {

Result<void> FullBodyIkWork::Reserve(usize bodyCount, usize targetCount,
                                     usize outputCount) noexcept {
    if (auto sized = bodies.TryResize(bodyCount); !sized) {
        return sized;
    }

    if (auto sized = pins.TryResize(targetCount); !sized) {
        return sized;
    }

    if (auto sized = points.TryResize(targetCount); !sized) {
        return sized;
    }

    if (auto sized = movedPoints.TryResize(targetCount); !sized) {
        return sized;
    }

    if (auto sized = bones.TryResize(outputCount); !sized) {
        return sized;
    }

    if (auto sized = positions.TryResize(outputCount); !sized) {
        return sized;
    }

    return rotations.TryResize(outputCount);
}

} // namespace rocks
