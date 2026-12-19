#include <World/LevelTransform.h>

namespace rocks {

LevelTransformParts LevelTransformPartsFor(bool hasParent, bool absoluteLocation,
                                           bool absoluteRotation, bool absoluteScale) noexcept {
    if (!hasParent) {
        return LevelTransformParts::All();
    }

    return LevelTransformParts{absoluteLocation, absoluteRotation, absoluteScale};
}

Transform ApplyLevelTransformTo(const Transform& level, const Transform& relative,
                                LevelTransformParts parts) noexcept {
    Transform out = relative;
    if (parts.location) {
        out.translation = level.TransformPoint(relative.translation);
    }

    if (parts.rotation) {
        // UE TransformRotation(Q) = GetRotation() * Q(Q 먼저 — Rocks Quaternion 곱과 같은 순서).
        out.rotation = level.rotation * relative.rotation;
    }

    if (parts.scale) {
        out.scale = level.scale * relative.scale;
    }

    return out;
}

Transform RemoveLevelTransformFrom(const Transform& level, const Transform& moved,
                                   LevelTransformParts parts) noexcept {
    Transform out = moved;
    if (parts.location) {
        out.translation =
            level.rotation.UnrotateVector(moved.translation - level.translation) / level.scale;
    }

    if (parts.rotation) {
        out.rotation = level.rotation.Conjugate() * moved.rotation;
    }

    if (parts.scale) {
        out.scale = moved.scale / level.scale;
    }

    return out;
}

bool IsIdentityLevelTransform(const Transform& level) noexcept {
    // UE AreRotationsEqual: 성분별로 identity(0,0,0,1)나 그 반대 부호(0,0,0,−1)와 허용 오차 안이면
    // 같은 회전이다.
    const double tolerance = LevelTransformIdentityTolerance;
    const Quatd& q = level.rotation;
    const bool axes =
        math::Abs(q.x) <= tolerance && math::Abs(q.y) <= tolerance && math::Abs(q.z) <= tolerance;
    const bool rotation =
        axes && (math::Abs(q.w - 1.0) <= tolerance || math::Abs(q.w + 1.0) <= tolerance);
    return rotation && level.translation.Equals(Vec3d::Zero(), LevelTransformIdentityTolerance) &&
           level.scale.Equals(Vec3d::One(), LevelTransformIdentityTolerance);
}

bool IsAcceptableLevelTransform(const Transform& level) noexcept {
    if (!level.IsValid()) {
        return false;
    }

    return level.scale.x != 0.0 && level.scale.y != 0.0 && level.scale.z != 0.0;
}

} // namespace rocks
