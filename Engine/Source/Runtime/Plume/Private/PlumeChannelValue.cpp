#include <Plume/PlumeChannelValue.h>

#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

bool PlumeChannelAccepts(PlumeTypeId variable, PlumeChannelValueKind kind) noexcept {
    switch (kind) {
    case PlumeChannelValueKind::Float:
        return variable == PlumeTypes::Float || variable == PlumeTypes::Double;
    case PlumeChannelValueKind::Vec2:
        return variable == PlumeTypes::Vec2;
    case PlumeChannelValueKind::Vec3:
        return variable == PlumeTypes::Vec3;
    case PlumeChannelValueKind::Vec4:
        return variable == PlumeTypes::Vec4;
    case PlumeChannelValueKind::Quat:
        return variable == PlumeTypes::Quat;
    case PlumeChannelValueKind::Color:
        return variable == PlumeTypes::Color;
    case PlumeChannelValueKind::Int: {
        if (variable == PlumeTypes::Int) {
            return true;
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(variable);
        return layout != nullptr && layout->typeClass == PlumeTypeClass::Enum;
    }
    case PlumeChannelValueKind::Bool:
        return variable == PlumeTypes::Bool;
    case PlumeChannelValueKind::Id:
        return variable == PlumeTypes::Id;
    case PlumeChannelValueKind::Position:
        return variable == PlumeTypes::Position;
    }

    return false;
}

const char* PlumeChannelValueKindName(PlumeChannelValueKind kind) noexcept {
    switch (kind) {
    case PlumeChannelValueKind::Float:
        return "float";
    case PlumeChannelValueKind::Vec2:
        return "vec2";
    case PlumeChannelValueKind::Vec3:
        return "vec3";
    case PlumeChannelValueKind::Vec4:
        return "vec4";
    case PlumeChannelValueKind::Quat:
        return "quat";
    case PlumeChannelValueKind::Color:
        return "color";
    case PlumeChannelValueKind::Int:
        return "int";
    case PlumeChannelValueKind::Bool:
        return "bool";
    case PlumeChannelValueKind::Id:
        return "id";
    case PlumeChannelValueKind::Position:
        return "position";
    }

    return "unknown";
}

} // namespace rocks
