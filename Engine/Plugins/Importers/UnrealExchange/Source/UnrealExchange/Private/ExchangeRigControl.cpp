#include "ExchangeRigControl.h"

#include "ExchangeRigValue.h"

#include <ControlRig/RigAngles.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>

namespace rocks::exchange_detail {

namespace exchange_rig_control {

using Field = ExchangeField;
constexpr ExchangeControlRigRow Row = ExchangeControlRigRow::Controls;

// UE ERigControlType이다.
enum class ValueType : uint8 {
    Bool,
    Float,
    Integer,
    Vector2D,
    Position,
    Scale,
    Rotator,
    Transform,
    TransformNoScale,
    EulerTransform,
    ScaleFloat
};
constexpr StringView ValueTypeNames[] = {
    "Bool",    "Float",     "Integer",          "Vector2D",       "Position",  "Scale",
    "Rotator", "Transform", "TransformNoScale", "EulerTransform", "ScaleFloat"};

// 아래 셋은 Rocks 열거의 차례다.
constexpr StringView RoleNames[] = {"AnimationControl", "AnimationChannel", "ProxyControl",
                                    "VisualCue"};
constexpr StringView AxisNames[] = {"X", "Y", "Z"};
constexpr StringView OrderNames[] = {"XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"};
static_assert(static_cast<usize>(RigControlRole::Display) == 3 &&
                  static_cast<usize>(RigControlAxis::Z) == 2 &&
                  static_cast<usize>(RigRotationOrder::ZYX) == 5,
              "the Unreal value names must follow the order of the Rocks values");

// UE ERigControlVisibility다.
enum class Visibility : uint8 {
    UserDefined,
    BasedOnSelection
};
constexpr StringView VisibilityNames[] = {"UserDefined", "BasedOnSelection"};
constexpr StringView VectorKeys[] = {"X", "Y", "Z"};
constexpr StringView RotatorKeys[] = {"Pitch", "Yaw", "Roll"};

// Transform에서 각도와 크기의 첫 수다.
constexpr uint32 AngleStart = 3;
constexpr uint32 ScaleStart = 6;

// UE는 Rotator의 제한만 X, Y, Z(Roll, Pitch, Yaw)의 차례로 센다. Transform의 제한은 Rocks와 같다.
constexpr uint32 RotatorLimits[] = {2, 0, 1};
// 두 회전이 같은지 보는 문턱이다. 약 0.005도다.
constexpr double SameRotation = 1.0 - 1.0e-9;

RigControlType RocksType(ValueType type) noexcept {
    switch (type) {
    case ValueType::Bool:
        return RigControlType::Bool;
    case ValueType::Float:
        return RigControlType::Float;
    case ValueType::Integer:
        return RigControlType::Int;
    case ValueType::Vector2D:
        return RigControlType::Vec2;
    case ValueType::Position:
        return RigControlType::Position;
    case ValueType::Scale:
        return RigControlType::Scale;
    case ValueType::Rotator:
        return RigControlType::Rotator;
    case ValueType::Transform:
    case ValueType::TransformNoScale:
    case ValueType::EulerTransform:
        return RigControlType::Transform;
    case ValueType::ScaleFloat:
        return RigControlType::ScaleFloat;
    }

    return RigControlType::Transform;
}

// 값의 수다. 크기의 수는 1에서, 나머지는 0에서 시작한다.
struct Numbers {
    static constexpr uint32 Capacity = RigControlNumberCount(RigControlType::Transform);

    double values[Capacity] = {};
    // 문서에 쓸 수 있는 수가 없다.
    bool isLost[Capacity] = {};

    bool IsExact() const noexcept {
        for (const bool lost : isLost) {
            if (lost) {
                return false;
            }
        }

        return true;
    }

    void LoseAll() noexcept {
        for (bool& lost : isLost) {
            lost = true;
        }
    }

    void Read(JsonValue value, uint32 index) noexcept {
        double number = 0.0;
        if (Number(value, number) && math::IsFinite(number)) {
            values[index] = number;
        } else {
            isLost[index] = true;
        }
    }

    void Read(JsonValue value, Span<const StringView> keys, uint32 first) noexcept {
        for (uint32 index = 0; index < keys.Size(); ++index) {
            Read(Member(value, keys[index]), first + index);
        }
    }

    void Set(const Rotator<double>& angles, uint32 first) noexcept {
        values[first] = angles.pitch;
        values[first + 1] = angles.yaw;
        values[first + 2] = angles.roll;
    }
};

Numbers ReadNumbers(JsonValue value, ValueType type) noexcept {
    Numbers numbers;
    const Span<const StringView> axes(VectorKeys);
    switch (type) {
    case ValueType::Bool: {
        bool isOn = false;
        numbers.isLost[0] = !ReadBool(value, isOn);
        numbers.values[0] = isOn ? 1.0 : 0.0;
        break;
    }
    case ValueType::ScaleFloat:
        numbers.values[0] = 1.0;
        numbers.Read(value, 0);
        break;
    case ValueType::Float:
    case ValueType::Integer:
        numbers.Read(value, 0);
        break;
    case ValueType::Vector2D:
        numbers.Read(value, axes.Slice(0, 2), 0);
        break;
    case ValueType::Scale:
        numbers.values[0] = numbers.values[1] = numbers.values[2] = 1.0;
        numbers.Read(value, axes, 0);
        break;
    case ValueType::Position:
        numbers.Read(value, axes, 0);
        break;
    case ValueType::Rotator:
        numbers.Read(value, Span<const StringView>(RotatorKeys), 0);
        break;
    case ValueType::EulerTransform:
        for (uint32 axis = 0; axis < 3; ++axis) {
            numbers.values[ScaleStart + axis] = 1.0;
        }

        numbers.Read(Member(value, "Location"), axes, 0);
        numbers.Read(Member(value, "Rotation"), Span<const StringView>(RotatorKeys), AngleStart);
        numbers.Read(Member(value, "Scale"), axes, ScaleStart);
        break;
    case ValueType::Transform:
    case ValueType::TransformNoScale: {
        Transform3d transform;
        const bool isExact = ExchangeRigContext::ReadTransform(value, transform);
        const auto angles = Rotator<double>::TryFromQuaternion(transform.rotation);
        if (!isExact || !angles) {
            numbers.LoseAll();
        }

        numbers.Set(angles ? angles.Value() : Rotator<double>(), AngleStart);
        for (uint32 axis = 0; axis < 3; ++axis) {
            numbers.values[axis] = transform.translation[axis];
            numbers.values[ScaleStart + axis] =
                type == ValueType::Transform ? transform.scale[axis] : 1.0;
        }

        break;
    }
    }

    return numbers;
}

// 회전의 첫 수다. 회전이 없는 종류면 거짓이다.
bool FindAngles(RigControlType type, uint32& first) noexcept {
    first = type == RigControlType::Transform ? AngleStart : 0;
    return type == RigControlType::Transform || type == RigControlType::Rotator;
}

Result<void> ReadShapeColor(ExchangeRigContext& context, JsonValue color, StringView name,
                            Color& out) noexcept {
    LinearColor read = LinearColor::FromSRGB(out);
    if (!color.IsValid()) {
        return Result<void>::Success();
    }

    if (!OptFloat(Member(color, "R"), read.r) || !OptFloat(Member(color, "G"), read.g) ||
        !OptFloat(Member(color, "B"), read.b) || !OptFloat(Member(color, "A"), read.a)) {
        return context.CorruptRow(Row, name);
    }

    out = read.ToSRGB();
    return Result<void>::Success();
}

// UE가 제한을 세는 수다. Bool에는 없고 TransformNoScale에는 크기가 없다.
uint32 LimitCount(ValueType type) noexcept {
    switch (type) {
    case ValueType::Bool:
        return 0;
    case ValueType::TransformNoScale:
        return ScaleStart;
    default:
        return RigControlNumberCount(RocksType(type));
    }
}

Result<void> ReadLimits(ExchangeRigContext& context, JsonValue element, JsonValue enabled,
                        ValueType type, StringView name, ControlRigControl& control) noexcept {
    const uint32 count = LimitCount(type);
    // 목록이 수보다 짧으면 UE는 하나도 쓰지 않는다.
    const bool isUsed = enabled.IsArray() && enabled.Size() >= count;
    const Numbers minimum = ReadNumbers(Member(element, "minimum"), type);
    const Numbers maximum = ReadNumbers(Member(element, "maximum"), type);
    ControlRigLimit limits[RigControlNumberCount(RigControlType::Transform)];
    bool hasAny = false;
    bool isLost = false;
    const auto read = [&](JsonValue item, usize index) noexcept -> Result<void> {
        bool hasMinimum = false;
        bool hasMaximum = false;
        if (!item.IsObject() || !OptBool(Member(item, "bMinimum"), hasMinimum) ||
            !OptBool(Member(item, "bMaximum"), hasMaximum)) {
            return context.CorruptRow(Row, name);
        }

        if (!isUsed || index >= count) {
            return Result<void>::Success();
        }

        const uint32 number =
            type == ValueType::Rotator ? RotatorLimits[index] : static_cast<uint32>(index);
        isLost = isLost || (hasMinimum && minimum.isLost[number]) ||
                 (hasMaximum && maximum.isLost[number]);
        ControlRigLimit& limit = limits[number];
        limit.minimum = minimum.values[number];
        limit.maximum = maximum.values[number];
        limit.hasMinimum = hasMinimum && !minimum.isLost[number];
        limit.hasMaximum = hasMaximum && !maximum.isLost[number];
        // UE는 둘이 거꾸로면 바꿔서 쓰고, Rocks는 최소를 쓴다.
        if (limit.hasMinimum && limit.hasMaximum && limit.minimum > limit.maximum) {
            limit.minimum = maximum.values[number];
            limit.maximum = minimum.values[number];
        }

        hasAny = hasAny || limit.hasMinimum || limit.hasMaximum;
        return Result<void>::Success();
    };
    if (auto done = context.ForEach(enabled, Row, name, read); !done) {
        return done;
    }

    if (isLost) {
        if (auto warned = context.WarnItem(
                Row, name, "a limit is not a usable number; that limit is not imported");
            !warned) {
            return warned;
        }
    }

    uint32 angles = 0;
    if (FindAngles(control.type, angles) && control.rotationOrder != RigRotationOrder::XYZ) {
        bool isLimited = false;
        for (uint32 axis = 0; axis < 3; ++axis) {
            isLimited =
                isLimited || limits[angles + axis].hasMinimum || limits[angles + axis].hasMaximum;
        }

        if (isLimited) {
            if (auto warned = context.WarnItem(
                    Row, name,
                    "Unreal limits the angles in the XYZ order, but this control uses another "
                    "rotation order; the limits act on other angles");
                !warned) {
                return warned;
            }
        }
    }

    if (type == ValueType::TransformNoScale) {
        hasAny = true;
        for (uint32 axis = 0; axis < 3; ++axis) {
            limits[ScaleStart + axis] = {
                .minimum = 1.0, .maximum = 1.0, .hasMinimum = true, .hasMaximum = true};
        }
    }

    return hasAny ? control.limits.TryAppend(
                        Span<const ControlRigLimit>(limits, RigControlNumberCount(control.type)))
                  : Result<void>::Success();
}

// value의 각도를 컨트롤의 차례로 맞춘다. 회전이 없는 종류면 하는 일이 없다.
void ConvertAngles(JsonValue element, ValueType type, RigRotationOrder order,
                   Numbers& value) noexcept {
    uint32 first = 0;
    if (!FindAngles(RocksType(type), first)) {
        return;
    }

    const Rotator<double> angles(value.values[first], value.values[first + 1],
                                 value.values[first + 2]);
    if (type == ValueType::Transform || type == ValueType::TransformNoScale) {
        if (order != RigRotationOrder::XYZ) {
            value.Set(RigAnglesFromRotation(angles.ToQuaternion(), order, Rotator<double>()),
                      first);
        }

        return;
    }

    // UE가 적은 각도는 이미 컨트롤의 차례다. 다만 UE의 자세는 각도가 아니라 변환에 있고, 옛
    // 에셋에서는 각도가 0으로 남아 있기도 하다. 둘이 다르면 변환이 맞다.
    const JsonValue transform = Member(element, "transform");
    Transform3d pose;
    if (transform.IsObject() && ExchangeRigContext::ReadTransform(transform, pose) &&
        math::Abs(Dot(RigRotationFromAngles(angles, order), pose.rotation)) < SameRotation) {
        value.Set(RigAnglesFromRotation(pose.rotation, order, Rotator<double>()), first);
    }
}

bool HasItems(JsonValue value) noexcept {
    return value.IsArray() && value.Size() != 0;
}

} // namespace exchange_rig_control

Result<void> ReadExchangeRigControl(ExchangeRigContext& context, JsonValue element, StringView name,
                                    ExchangeRigControl& out) noexcept {
    using namespace exchange_rig_control;
    ControlRigControl& control = out.control;
    const JsonValue settings = Member(element, "settings");
    if (!settings.IsObject()) {
        return context.CorruptRow(Row, name);
    }

    ValueType type = ValueType::EulerTransform;
    Visibility visibility = Visibility::UserDefined;
    RigRotationOrder order = RigRotationOrder::XYZ;
    bool usesOrder = false;
    bool isCurve = false;
    bool drawsLimits = true;
    bool isGrouped = false;
    bool isSpaceFixed = false;
    const Field fields[] = {
        {"AnimationType", control.role, RoleNames},
        {"ControlType", type, ValueTypeNames},
        {"DisplayName", out.displayName},
        {"PrimaryAxis", control.primaryAxis, AxisNames},
        {"bShapeVisible", control.isShapeVisible},
        {"ShapeName", control.shapeName},
        {"PreferredRotationOrder", order, OrderNames},
        {"bUsePreferredRotationOrder", usesOrder},
        {"bIsCurve", isCurve},
        {"bDrawLimits", drawsLimits},
        {"ShapeVisibility", visibility, VisibilityNames},
        {"bGroupWithParentControl", isGrouped},
        {"bRestrictSpaceSwitching", isSpaceFixed},
        // 아래에서 읽거나 쓰지 않는다.
        Field::Ignored("ShapeColor"),
        Field::Ignored("LimitEnabled"),
        Field::Ignored("bIsTransientControl"),
        Field::Ignored("ControlEnum"),
        Field::Ignored("Customization"),
        Field::Ignored("DrivenControls"),
        Field::Ignored("FilteredChannels"),
    };
    ExchangeFieldReader reader = context.MakeReader(Row, name);
    if (auto read = reader.Read(settings, fields); !read) {
        return read;
    }

    const JsonValue custom = Member(settings, "Customization");
    out.hasEditorSettings =
        isCurve || !drawsLimits || visibility != Visibility::UserDefined || isGrouped ||
        isSpaceFixed || Member(settings, "ControlEnum").IsObject() ||
        HasItems(Member(custom, "AvailableSpaces")) || HasItems(Member(custom, "RemovedSpaces")) ||
        HasItems(Member(settings, "DrivenControls")) ||
        HasItems(Member(settings, "FilteredChannels"));
    if (auto read =
            ReadShapeColor(context, Member(settings, "ShapeColor"), name, control.shapeColor);
        !read) {
        return read;
    }

    control.type = RocksType(type);
    // 쓰지 않으면 UE의 각도는 FRotator이고 그것이 XYZ다.
    control.rotationOrder = usesOrder ? order : RigRotationOrder::XYZ;
    Numbers value = ReadNumbers(Member(element, "value"), type);
    const bool hasShape =
        ExchangeRigContext::ReadTransform(Member(element, "shape"), control.shapeTransform);
    if (!value.IsExact() || !hasShape) {
        if (auto warned = context.WarnItem(
                Row, name, "the value or the shape cannot be used; the default is used");
            !warned) {
            return warned;
        }
    }

    ConvertAngles(element, type, control.rotationOrder, value);
    const Span<const double> numbers(value.values, RigControlNumberCount(control.type));
    if (auto added = control.value.TryAppend(numbers); !added) {
        return added;
    }

    return ReadLimits(context, element, Member(settings, "LimitEnabled"), type, name, control);
}

} // namespace rocks::exchange_detail
