#include "RigChainPath.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

void RigChainPath::Measure(Span<const Transform3d> places) noexcept {
    distances[0] = 0.0;
    for (usize index = 1; index < places.Size(); ++index) {
        distances[index] = distances[index - 1] +
                           Distance(places[index - 1].translation, places[index].translation);
    }
}

double RigChainPath::RatioOf(usize element) const noexcept {
    if (Length() > 0.0) {
        return distances[element] / Length();
    }

    return element == 0 ? 0.0
                        : static_cast<double>(element) / static_cast<double>(distances.Size() - 1);
}

usize RigChainPath::SegmentAt(double distance) const noexcept {
    usize found = 0;
    for (usize segment = 0; segment + 1 < distances.Size(); ++segment) {
        if (distances[segment] <= distance && distances[segment] < distances[segment + 1]) {
            found = segment;
        }
    }

    return found;
}

double RigChainPath::RatioIn(usize segment, double distance) const noexcept {
    if (segment + 1 >= distances.Size()) {
        return 0.0;
    }

    const double length = distances[segment + 1] - distances[segment];
    return length > 0.0 ? math::Clamp((distance - distances[segment]) / length, 0.0, 1.0) : 0.0;
}

} // namespace rocks::rig_nodes
