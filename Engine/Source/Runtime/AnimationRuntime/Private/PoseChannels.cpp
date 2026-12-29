#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseChannels.h>

namespace rocks {

Result<void> PoseChannels::TryAssign(const PoseChannels& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    if (auto copied = OverrideCurves(curves, other.curves); !copied) {
        return copied;
    }

    return attributes.TryAssign(other.attributes);
}

} // namespace rocks
