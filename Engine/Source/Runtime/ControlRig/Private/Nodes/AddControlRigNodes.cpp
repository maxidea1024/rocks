#include "BuiltInRigNodes.h"
#include "RigControlNumbers.h"
#include "RigElementAccess.h"
#include "RigElementBuild.h"
#include "RigNodeTable.h"

#include <ControlRig/RigAddControlProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigSpace.generated.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/NodePropertyReader.h>

// 만들기 이벤트에서 컨트롤을 더하는 노드다(Docs/Design/ControlRig 9.9절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigPoseKind BothPoses[] = {RigPoseKind::Initial, RigPoseKind::Current};

// 컨트롤의 값에서 핀 하나가 맡는 부분이다. 키에 종류가 들어 있어, 종류를 바꾸면 앞 종류에 적은
// 값을 쓰지 않는다: Position의 0이 Scale의 0이 되지 않는다. 화면에는 종류를 빼고 보인다.
struct ControlPart {
    RigControlType control;
    Type type;
    // 컨트롤의 수 가운데 첫 번호다.
    uint32 first;
    StringView valueKey;
    StringView valueLabel;
    StringView minimumKey;
    StringView minimumLabel;
    StringView maximumKey;
    StringView maximumLabel;
    // 핀의 기본값이다. 성분마다 같다.
    double value;
    double minimum;
    double maximum;
};

constexpr ControlPart Parts[] = {
    {RigControlType::Bool, Type::Bool, 0, "ValueBool", "Value", "", "", "", "", 0.0, 0.0, 0.0},
    {RigControlType::Int, Type::Int, 0, "ValueInt", "Value", "MinimumInt", "Minimum", "MaximumInt",
     "Maximum", 0.0, 0.0, 100.0},
    {RigControlType::Float, Type::Float, 0, "ValueFloat", "Value", "MinimumFloat", "Minimum",
     "MaximumFloat", "Maximum", 0.0, 0.0, 100.0},
    {RigControlType::ScaleFloat, Type::Float, 0, "ValueScaleFloat", "Value", "MinimumScaleFloat",
     "Minimum", "MaximumScaleFloat", "Maximum", 1.0, 0.0, 10.0},
    {RigControlType::Vec2, Type::Vec2, 0, "ValueVec2", "Value", "MinimumVec2", "Minimum",
     "MaximumVec2", "Maximum", 0.0, 0.0, 1.0},
    {RigControlType::Position, Type::Vec3, 0, "ValuePosition", "Value", "MinimumPosition",
     "Minimum", "MaximumPosition", "Maximum", 0.0, -100.0, 100.0},
    {RigControlType::Scale, Type::Vec3, 0, "ValueScale", "Value", "MinimumScale", "Minimum",
     "MaximumScale", "Maximum", 1.0, 0.0, 10.0},
    {RigControlType::Rotator, Type::Rotator, 0, "ValueRotator", "Value", "MinimumRotator",
     "Minimum", "MaximumRotator", "Maximum", 0.0, -180.0, 180.0},
    {RigControlType::Transform, Type::Vec3, 0, "ValueTransformTranslation", "Translation",
     "MinimumTransformTranslation", "Minimum Translation", "MaximumTransformTranslation",
     "Maximum Translation", 0.0, -100.0, 100.0},
    {RigControlType::Transform, Type::Rotator, 3, "ValueTransformRotation", "Rotation",
     "MinimumTransformRotation", "Minimum Rotation", "MaximumTransformRotation", "Maximum Rotation",
     0.0, -180.0, 180.0},
    {RigControlType::Transform, Type::Vec3, 6, "ValueTransformScale", "Scale",
     "MinimumTransformScale", "Minimum Scale", "MaximumTransformScale", "Maximum Scale", 1.0, 0.0,
     10.0},
};

constexpr RigPinDefault DefaultOf(Type type, double number) noexcept {
    switch (type) {
    case Type::Vec2:
        return Vec2d(number, number);
    case Type::Vec3:
        return Vec3d(number, number, number);
    case Type::Rotator:
        return Rotator<double>(number, number, number);
    default:
        return number;
    }
}

constexpr RigNodePin PartPin(const ControlPart& part, StringView key, StringView label,
                             double number) noexcept {
    return Labeled(RigInputPin(key, part.type, DefaultOf(part.type, number)), label);
}

struct AddControlSettings {
    RigControlType type = RigControlType::Transform;
    RigControlRole role = RigControlRole::Animated;
    RigControlAxis primaryAxis = RigControlAxis::X;
    RigRotationOrder rotationOrder = RigRotationOrder::XYZ;
    bool hasMinimum = false;
    bool hasMaximum = false;
};

template <typename E>
Result<void> ReadEnum(nodegraph::NodePropertyReader& properties, StringView field, E last,
                      E& out) noexcept {
    auto value = properties.ReadInteger(field, static_cast<int64>(out));
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (value.Value() < 0 || value.Value() > static_cast<int64>(last)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = static_cast<E>(value.Value());
    return Result<void>::Success();
}

Result<void> ReadBool(nodegraph::NodePropertyReader& properties, StringView field,
                      bool& out) noexcept {
    auto value = properties.ReadBool(field, out);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out = value.Value();
    return Result<void>::Success();
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            AddControlSettings& out) noexcept {
    if (auto read = ReadEnum(properties, "type", RigControlType::Transform, out.type); !read) {
        return read;
    }

    if (auto read = ReadEnum(properties, "role", RigControlRole::Display, out.role); !read) {
        return read;
    }

    if (auto read = ReadEnum(properties, "primaryAxis", RigControlAxis::Z, out.primaryAxis);
        !read) {
        return read;
    }

    if (auto read = ReadEnum(properties, "rotationOrder", RigRotationOrder::ZYX, out.rotationOrder);
        !read) {
        return read;
    }

    if (auto read = ReadBool(properties, "hasMinimum", out.hasMinimum); !read) {
        return read;
    }

    if (auto read = ReadBool(properties, "hasMaximum", out.hasMaximum); !read) {
        return read;
    }

    // Bool에는 제한이 없다.
    out.hasMinimum = out.hasMinimum && out.type != RigControlType::Bool;
    out.hasMaximum = out.hasMaximum && out.type != RigControlType::Bool;
    return Result<void>::Success();
}

Result<void> ReadSettings(RigSettingsReader& reader, AddControlSettings& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

constexpr RigNodePin FirstPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Parent", Type::Element),
    RigInputPin("Name", Type::Name),
    RigInputPin("Offset", Type::Transform),
    Labeled(RigEnumPin("OffsetSpace", RigSpace::Local), "Offset Space"),
};
constexpr RigNodePin LastPins[] = {
    RigInputPin("Shape", Type::Name),
    RigInputPin("Color", Type::Color, LinearColor(1.0f, 0.0f, 0.0f, 1.0f)),
    Labeled(RigInputPin("ShapeTransform", Type::Transform), "Shape Transform"),
    RigInputPin("Visible", Type::Bool, true),
    RigExecuteOutputPin(),
    RigOutputPin("Item", Type::Element),
};

Result<void> DescribePins(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    AddControlSettings settings;
    if (auto read = ReadProperties(properties, settings); !read) {
        return read;
    }

    const auto addParts = [&](auto&& pinOf) noexcept -> Result<void> {
        for (const ControlPart& part : Parts) {
            if (part.control == settings.type) {
                if (auto added = pins.Add(pinOf(part)); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    if (auto added = addParts([](const ControlPart& part) noexcept {
            return PartPin(part, part.valueKey, part.valueLabel, part.value);
        });
        !added) {
        return added;
    }

    if (settings.hasMinimum) {
        if (auto added = addParts([](const ControlPart& part) noexcept {
                return PartPin(part, part.minimumKey, part.minimumLabel, part.minimum);
            });
            !added) {
            return added;
        }
    }

    if (settings.hasMaximum) {
        if (auto added = addParts([](const ControlPart& part) noexcept {
                return PartPin(part, part.maximumKey, part.maximumLabel, part.maximum);
            });
            !added) {
            return added;
        }
    }

    return AddPins(pins, LastPins);
}

// 컨트롤의 수를 핀들에서 읽는다. next는 읽을 핀의 번호이고 읽은 만큼 나아간다.
RigControlValue ReadNumbers(RigControlType type, Inputs inputs, uint32& next) noexcept {
    RigControlValue value;
    for (const ControlPart& part : Parts) {
        if (part.control == type) {
            PutControlNumbers(inputs[next++], part.first, value);
        }
    }

    return value;
}

bool IsFinite(const RigControlValue& value) noexcept {
    for (const double number : value.numbers) {
        if (!math::IsFinite(number)) {
            return false;
        }
    }

    return true;
}

void ExecuteAddControl(RigExecutionContext& context, const void* settings, Inputs inputs,
                       Outputs outputs) noexcept {
    RigHierarchyBuilder* const builder = context.Builder();
    RigElementKey key{RigElementKind::Control, inputs[1].Get<Name>()};
    Transform3d offset = inputs[2].Get<Transform3d>();
    uint32 parent = RigHierarchy::NoElement;
    if (builder == nullptr || !ReadBuildParent(context, inputs[0], parent) ||
        !NormalizeTarget(context, key, offset)) {
        return;
    }

    const auto& chosen = *static_cast<const AddControlSettings*>(settings);
    RigControlSettings control;
    control.type = chosen.type;
    control.role = chosen.role;
    control.primaryAxis = chosen.primaryAxis;
    control.rotationOrder = chosen.rotationOrder;
    uint32 next = 4;
    const RigControlValue value = ReadNumbers(chosen.type, inputs, next);
    if (chosen.hasMinimum) {
        const RigControlValue minimum = ReadNumbers(chosen.type, inputs, next);
        for (uint32 index = 0; index < RigControlNumberCount(chosen.type); ++index) {
            control.limits[index].minimum = minimum.numbers[index];
            control.limits[index].hasMinimum = true;
        }
    }

    if (chosen.hasMaximum) {
        const RigControlValue maximum = ReadNumbers(chosen.type, inputs, next);
        for (uint32 index = 0; index < RigControlNumberCount(chosen.type); ++index) {
            control.limits[index].maximum = maximum.numbers[index];
            control.limits[index].hasMaximum = true;
        }
    }

    control.shape.name = inputs[next].Get<Name>();
    control.shape.transform = inputs[next + 2].Get<Transform3d>();
    control.shape.isVisible = inputs[next + 3].Get<bool>();
    if (!ReadShapeColor(context, key, inputs[next + 1], control.shape.color) ||
        !NormalizeTarget(context, key, control.shape.transform)) {
        return;
    }

    if (!IsFinite(value) || !control.IsValid()) {
        context.Fail(RigNodeError::NotFinite, key);
        return;
    }

    key.name = FindFreeName(context, key);
    if (key.name.IsNone()) {
        return;
    }

    const bool isGlobal = ReadSpace(inputs[3]) == RigSpace::Global;
    const auto added =
        builder->AddControl(key.name, parent, control, isGlobal ? Transform3d() : offset);
    if (!added) {
        ReportBuild(context, key, added.Error());
        return;
    }

    for (const RigPoseKind pose : BothPoses) {
        if (isGlobal) {
            (void)context.Hierarchy().SetControlOffset(added.Value(), offset, RigSpace::Global,
                                                       pose);
        }

        (void)context.Hierarchy().SetControlValue(added.Value(), value, pose);
    }

    outputs[0].Get<RigElementRef>() = RigElementRef{key, added.Value()};
}

constexpr RigNodeType Nodes[] = {
    WithSettings<AddControlSettings, &ReadSettings>(WithProperties(
        ExecutionNode("Rig.AddControl", "Add Control", "Hierarchy|Construction", FirstPins,
                      &ExecuteAddControl,
                      "Create Spawn New Channel Animation Construction Float Vector Position "
                      "Rotation Scale Bool Integer",
                      "Adds a control. The type in the properties decides the value and limit "
                      "pins. Leave Parent empty to add a control without a parent. When the rig "
                      "already has a control with the name, a number is added to the name and Item "
                      "returns the new name. Give controls that animations or game code find by "
                      "name names that do not collide. Works only in the construction event."),
        &GeneratedType<RigAddControlProperties>::Schema, &DescribePins)),
};

} // namespace

Span<const RigNodeType> AddControlNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
