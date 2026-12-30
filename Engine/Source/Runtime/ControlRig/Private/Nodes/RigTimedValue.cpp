#include "RigTimedValue.h"

#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigTransformMath.h>

namespace rocks::rig_nodes {

bool ReadTimed(RigNodeContext& context, const RigValueView& value, RigTimedRole role,
               Transform3d& out) noexcept {
    out = Transform3d();
    if (value.Type() == RigValueType::Transform) {
        const Transform3d& given = value.Get<Transform3d>();
        if (!given.translation.IsFinite() || !given.scale.IsFinite()) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }

        return ReadTransform(context, given, out);
    }

    if (value.Type() == RigValueType::Quaternion) {
        return ReadRotation(context, value.Get<Quatd>(), out.rotation);
    }

    const RigNumbers numbers = ReadNumbers(value);
    const bool isFactor = role == RigTimedRole::Factor;
    Vec3d& place = isFactor ? out.scale : out.translation;
    double* const parts[] = {&place.x, &place.y, &place.z};
    for (uint32 index = 0; index < numbers.count; ++index) {
        *parts[index] = numbers.values[index];
    }

    if (!place.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    return true;
}

void WriteTimed(RigNodeContext& context, const Transform3d& value, RigTimedRole role,
                const RigValueSlot& target) noexcept {
    const RigValueType type = target.Type();
    if (type == RigValueType::Transform) {
        WriteTransform(context, value, target);
        return;
    }

    if (type == RigValueType::Quaternion) {
        WriteRotation(context, value.rotation, target);
        return;
    }

    const Vec3d& place = role == RigTimedRole::Factor ? value.scale : value.translation;
    RigNumbers numbers;
    numbers.values[0] = place.x;
    numbers.values[1] = place.y;
    numbers.values[2] = place.z;
    numbers.count = type == RigValueType::Float ? 1 : type == RigValueType::Vec2 ? 2 : 3;
    WriteNumbers(context, numbers, false, target);
}

Transform3d MixTimed(const Transform3d& from, const Transform3d& to, double ratio) noexcept {
    return Transform3d(NormalizedRigRotation(MixedRotation(from.rotation, to.rotation, ratio)),
                       Lerp(from.translation, to.translation, ratio),
                       Lerp(from.scale, to.scale, ratio));
}

bool KeepTimed(RigNodeContext& context, const Transform3d& next, Transform3d& state) noexcept {
    if (!next.translation.IsFinite() || !next.scale.IsFinite() || !next.rotation.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    state = next;
    return true;
}

} // namespace rocks::rig_nodes
