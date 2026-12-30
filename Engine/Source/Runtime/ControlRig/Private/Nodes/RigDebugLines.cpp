#include "RigDebugLines.h"

#include <ControlRig/RigDebugOutput.h>

namespace rocks::rig_nodes {

void RigDebugLines::Add(const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d start = space_.TransformPoint(from);
    const Vec3d end = space_.TransformPoint(to);
    if (!start.IsFinite() || !end.IsFinite()) {
        context_.Fail(RigNodeError::NotFinite);
        return;
    }

    if (count_ == MaxPoints) {
        Send();
    }

    points_[count_++] = start;
    points_[count_++] = end;
}

void RigDebugLines::Send() noexcept {
    if (count_ != 0) {
        context_.Debug()->DrawLines(Span<const Vec3d>(points_, count_), color_, thickness_);
        count_ = 0;
    }
}

} // namespace rocks::rig_nodes
