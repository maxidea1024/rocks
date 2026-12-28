#include <Core/Math/MathUtility.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {

namespace {

usize ComponentCount(RetargetGameValueKind kind) noexcept {
    switch (kind) {
    case RetargetGameValueKind::Vector:
        return 3;
    case RetargetGameValueKind::Rotation:
        return RetargetGameValue::MaxComponents;
    case RetargetGameValueKind::Number:
    case RetargetGameValueKind::Bool:
        break;
    }

    return 1;
}

} // namespace

RetargetGameValue RetargetGameValue::Number(Name name, double value) noexcept {
    return {name, RetargetGameValueKind::Number, {value}};
}

RetargetGameValue RetargetGameValue::Bool(Name name, bool value) noexcept {
    return {name, RetargetGameValueKind::Bool, {value ? 1.0 : 0.0}};
}

RetargetGameValue RetargetGameValue::Vector(Name name, const Vec3d& value) noexcept {
    return {name, RetargetGameValueKind::Vector, {value.x, value.y, value.z}};
}

RetargetGameValue RetargetGameValue::Rotation(Name name, const Quatd& value) noexcept {
    return {name, RetargetGameValueKind::Rotation, {value.x, value.y, value.z, value.w}};
}

bool RetargetGameValue::IsUsable() const noexcept {
    for (usize index = 0; index < ComponentCount(kind); ++index) {
        if (!math::IsFinite(components[index])) {
            return false;
        }
    }

    return kind != RetargetGameValueKind::Rotation ||
           Quatd(components[0], components[1], components[2], components[3]).TryNormalize().IsOk();
}

} // namespace rocks
