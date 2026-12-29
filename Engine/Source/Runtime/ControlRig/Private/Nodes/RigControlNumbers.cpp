#include "RigControlNumbers.h"

#include "RigNumbers.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

using Type = RigValueType;

void PutControlNumbers(const RigValueView& value, uint32 first, RigControlValue& target) noexcept {
    switch (value.Type()) {
    case Type::Bool:
        target = RigControlValue::FromBool(value.Get<bool>());
        break;
    case Type::Int:
        target = RigControlValue::FromInt(value.Get<int32>());
        break;
    case Type::Float:
        target.numbers[first] = value.Get<double>();
        break;
    case Type::Vec2:
        target = RigControlValue::FromVec2(value.Get<Vec2d>());
        break;
    case Type::Vec3:
        target.SetVec3(first, value.Get<Vec3d>());
        break;
    case Type::Rotator:
        target.SetRotator(first, value.Get<Rotator<double>>());
        break;
    default:
        break;
    }
}

void WriteControlNumbers(RigNodeContext& context, const RigControlValue& value, uint32 first,
                         const RigValueSlot& target) noexcept {
    switch (target.Type()) {
    case Type::Bool:
        target.Get<bool>() = value.AsBool();
        break;
    case Type::Int:
        target.Get<int32>() = value.AsInt();
        break;
    case Type::Float:
        WriteNumber(context, value.numbers[first], false, target);
        break;
    case Type::Vec2:
        target.Get<Vec2d>() = value.AsVec2();
        break;
    case Type::Vec3:
        target.Get<Vec3d>() = value.AsVec3(first);
        break;
    case Type::Rotator:
        target.Get<Rotator<double>>() = value.AsRotator(first);
        break;
    default:
        break;
    }
}

bool ReadShapeColor(RigNodeContext& context, const RigElementKey& control,
                    const RigValueView& value, Color& out) noexcept {
    const LinearColor& color = value.Get<LinearColor>();
    if (!math::IsFinite(color.r) || !math::IsFinite(color.g) || !math::IsFinite(color.b) ||
        !math::IsFinite(color.a)) {
        context.Fail(RigNodeError::NotFinite, control);
        return false;
    }

    out = color.ToSRGB();
    return true;
}

} // namespace rocks::rig_nodes
