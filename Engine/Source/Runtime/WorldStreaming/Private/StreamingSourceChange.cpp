#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <WorldStreaming/StreamingSourceChange.h>

namespace rocks {

namespace {

constexpr double UnitRotationTolerance = 1.0e-4;

bool SameShape(const StreamingSourceShape& left, const StreamingSourceShape& right) noexcept {
    return left.useGridLoadingRange == right.useGridLoadingRange &&
           left.loadingRangeScale == right.loadingRangeScale && left.radius == right.radius &&
           left.isSector == right.isSector && left.sectorAngle == right.sectorAngle &&
           left.location == right.location && left.rotation == right.rotation;
}

bool SameShapes(const StreamingSource& left, const StreamingSource& right) noexcept {
    if (left.shapes.Size() != right.shapes.Size()) {
        return false;
    }

    for (usize index = 0; index < left.shapes.Size(); ++index) {
        if (!SameShape(left.shapes[index], right.shapes[index])) {
            return false;
        }
    }

    return true;
}

bool SameGrids(const StreamingSource& left, const StreamingSource& right) noexcept {
    if (left.targetBehavior != right.targetBehavior ||
        left.targetGrids.Size() != right.targetGrids.Size()) {
        return false;
    }

    for (usize index = 0; index < left.targetGrids.Size(); ++index) {
        if (!(left.targetGrids[index] == right.targetGrids[index])) {
            return false;
        }
    }

    return true;
}

bool SamePlace(const StreamingSource& used, const StreamingSource& now) noexcept {
    if ((now.location - used.location).LengthSquared() >
        StreamingSourceMoveThreshold * StreamingSourceMoveThreshold) {
        return false;
    }

    if (used.rotation == now.rotation) {
        return true;
    }

    auto before = Rotator<double>::TryFromQuaternion(used.rotation);
    auto after = Rotator<double>::TryFromQuaternion(now.rotation);
    if (!before || !after) {
        return false;
    }

    const Rotator<double>& a = before.Value();
    const Rotator<double>& b = after.Value();
    return math::Abs(Rotator<double>::NormalizeAxis(b.pitch - a.pitch)) +
               math::Abs(Rotator<double>::NormalizeAxis(b.yaw - a.yaw)) +
               math::Abs(Rotator<double>::NormalizeAxis(b.roll - a.roll)) <=
           StreamingSourceTurnThreshold;
}

bool SameSource(const StreamingSource& used, const StreamingSource& now) noexcept {
    const Vec3d still{};
    return used.targetState == now.targetState &&
           used.blockOnSlowLoading == now.blockOnSlowLoading && used.priority == now.priority &&
           used.force2D == now.force2D && (used.velocity == still) == (now.velocity == still) &&
           SameGrids(used, now) && SameShapes(used, now) && SamePlace(used, now);
}

} // namespace

bool IsUsableStreamingSource(const StreamingSource& source) noexcept {
    return source.location.IsFinite() && source.rotation.IsFinite() && source.velocity.IsFinite() &&
           source.rotation.IsNormalized(UnitRotationTolerance);
}

bool MatchesStreamingSources(Span<const StreamingSource> used,
                             Span<const StreamingSource> now) noexcept {
    if (used.Size() != now.Size()) {
        return false;
    }

    for (usize index = 0; index < used.Size(); ++index) {
        if (!SameSource(used[index], now[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
