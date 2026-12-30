#include "RigValueConversion.h"

#include "RigArrayOperation.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

template <typename From, typename To, typename Convert>
void ConvertEach(const void* source, void* target, uint32 count, Convert convert) noexcept {
    const From* const from = static_cast<const From*>(source);
    To* const to = static_cast<To*>(target);
    for (uint32 index = 0; index < count; ++index) {
        convert(from[index], to[index]);
    }
}

} // namespace

bool CanConvertValue(RigValueType from, RigValueType to) noexcept {
    if (from == to) {
        return true;
    }

    switch (to) {
    case Type::Int:
        return from == Type::Bool || from == Type::Enum;
    case Type::Float:
        return from == Type::Bool || from == Type::Int;
    case Type::Rotator:
        return from == Type::Quaternion;
    case Type::Quaternion:
        return from == Type::Rotator;
    default:
        return false;
    }
}

void ConvertValues(RigNodeContext& context, RigValueType from, const void* source, RigValueType to,
                   void* target, uint32 count) noexcept {
    // 열거형과 정수는 같은 int32다.
    if (from == to || from == Type::Enum) {
        MoveItems(to, target, source, count);
        return;
    }

    if (to == Type::Int) {
        ConvertEach<bool, int32>(source, target, count,
                                 [](bool value, int32& out) noexcept { out = value ? 1 : 0; });
    } else if (from == Type::Bool) {
        ConvertEach<bool, double>(source, target, count, [](bool value, double& out) noexcept {
            out = value ? 1.0 : 0.0;
        });
    } else if (from == Type::Int) {
        ConvertEach<int32, double>(source, target, count, [](int32 value, double& out) noexcept {
            out = static_cast<double>(value);
        });
    } else if (from == Type::Rotator) {
        ConvertEach<Rotator<double>, Quatd>(
            source, target, count,
            [](const Rotator<double>& value, Quatd& out) noexcept { out = value.ToQuaternion(); });
    } else {
        ConvertEach<Quatd, Rotator<double>>(
            source, target, count, [&](const Quatd& value, Rotator<double>& out) noexcept {
                if (const auto angles = Rotator<double>::TryFromQuaternion(value); angles) {
                    out = angles.Value();
                } else {
                    context.Fail(RigNodeError::NotFinite);
                }
            });
    }
}

} // namespace rocks::rig_nodes
