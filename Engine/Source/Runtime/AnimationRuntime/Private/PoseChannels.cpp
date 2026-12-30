#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseChannels.h>

namespace rocks {

Result<void> PoseChannels::TryAssign(const PoseChannels& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    // 자리를 먼저 잡아 커브만 바뀌고 끝나지 않게 한다.
    if (auto reserved = attributes.TryReserve(other.attributes.Size()); !reserved) {
        return reserved;
    }

    if (auto copied = OverrideCurves(curves, other.curves); !copied) {
        return copied;
    }

    return attributes.TryAssign(other.attributes);
}

} // namespace rocks
