#include "IkRigNodeSettings.h"

#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <Core/Text/StringView.h>
#include <IkRigAnimation/AnimationIkGoalPins.generated.h>
#include <IkRigAnimation/AnimationIkGoalPins.h>
#include <IkRigAnimation/IkRigNodeKeys.h>
#include <Meta/GeneratedType.h>

namespace rocks {

namespace ik_rig_node_settings {

inline constexpr uint32 PinsPerGoal = 4;
// 자세 입력과 출력, 가중이다.
inline constexpr uint32 OtherPins = 3;
static_assert(MaxIkGoalPins * PinsPerGoal + OtherPins <= AnimationNodePinList::MaxPins);

inline constexpr float DefaultWeight = 1.0f;

Result<nodegraph::NodePropertyList> OpenGoals(nodegraph::NodePropertyReader& properties) noexcept {
    auto goals = properties.OpenStructArray("goals", GeneratedType<AnimationIkGoalPins>::Schema());
    if (goals && goals.Value().Count() > MaxIkGoalPins) {
        return Result<nodegraph::NodePropertyList>::Failure(ErrorCode::InvalidArgument);
    }

    return goals;
}

// 이름 밖의 칸이다.
Result<void> ReadGoalFields(nodegraph::NodePropertyReader& properties,
                            IkGoalPinSettings& out) noexcept {
    animation_nodes::AnimationPropertyFields fields(properties);
    fields.Bool("position", out.position);
    fields.Bool("positionAlpha", out.positionAlpha);
    fields.Bool("rotation", out.rotation);
    fields.Bool("rotationAlpha", out.rotationAlpha);
    fields.Enum("positionSpace", IkGoalSpaceCount, out.positionSpace);
    fields.Enum("rotationSpace", IkGoalSpaceCount, out.rotationSpace);
    // 값을 받지 않는 칸의 비율은 뜻이 없다.
    out.positionAlpha = out.positionAlpha && out.position;
    out.rotationAlpha = out.rotationAlpha && out.rotation;
    return fields.Finish();
}

Result<void> ReadGoal(AnimationSettingsReader& reader, Span<const IkGoalPinSettings> before,
                      IkGoalPinSettings& out) noexcept {
    auto name = reader.ReadName("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const IkGoalPinSettings& earlier : before) {
        if (earlier.name == name.Value()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    out.name = name.Value();
    return ReadGoalFields(reader.Properties(), out);
}

Result<void> ReadGoals(AnimationSettingsReader& reader,
                       Span<const IkGoalPinSettings>& out) noexcept {
    auto opened = OpenGoals(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto goals = reader.NewArray<IkGoalPinSettings>(opened.Value().Count());
    if (!goals) {
        return Result<void>::Failure(goals.Error());
    }

    const Span<IkGoalPinSettings> values = goals.Value();
    for (usize index = 0; index < values.Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        AnimationSettingsReader nested = reader.Nested(element.Value());
        if (auto read = ReadGoal(nested, values.Left(index), values[index]); !read) {
            return read;
        }
    }

    out = values;
    return Result<void>::Success();
}

Result<void> AddGoalPin(AnimationNodePinList& pins, StringView goal, StringView suffix,
                        AnimationPinType type, AnimationValueSlot defaultValue) noexcept {
    auto key = pins.JoinText(goal, suffix);
    return key ? pins.Add(AnimationInputPin(key.Value(), type, defaultValue))
               : Result<void>::Failure(key.Error());
}

Result<void> AddGoalPins(AnimationNodePinList& pins, StringView goal,
                         const IkGoalPinSettings& settings) noexcept {
    const AnimationValueSlot whole = AnimationValueSlot::FromFloat(1.0f);
    struct Pin {
        bool isShown;
        StringView suffix;
        AnimationPinType type;
        AnimationValueSlot defaultValue;
    };
    const Pin shown[PinsPerGoal] = {
        {settings.position, ".Position", AnimationPinType::Vec3, {}},
        {settings.positionAlpha, ".PositionAlpha", AnimationPinType::Float, whole},
        {settings.rotation, ".Rotation", AnimationPinType::Vec3, {}},
        {settings.rotationAlpha, ".RotationAlpha", AnimationPinType::Float, whole},
    };
    for (const Pin& pin : shown) {
        if (!pin.isShown) {
            continue;
        }

        if (auto added = AddGoalPin(pins, goal, pin.suffix, pin.type, pin.defaultValue); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// index보다 앞에 이름이 같은 줄이 있는지다. 이름은 대소문자를 가리지 않는다.
Result<bool> IsRepeated(nodegraph::NodePropertyList& goals, usize index, StringView name) noexcept {
    for (usize earlier = 0; earlier < index; ++earlier) {
        auto element = goals.Element(earlier);
        if (!element) {
            return Result<bool>::Failure(element.Error());
        }

        auto other = element.Value().ReadText("name");
        if (!other) {
            return Result<bool>::Failure(other.Error());
        }

        if (EqualsIgnoringAsciiCase(other.Value(), name)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> DescribeGoal(nodegraph::NodePropertyList& goals, usize index,
                          AnimationNodePinList& pins) noexcept {
    auto element = goals.Element(index);
    if (!element) {
        return Result<void>::Failure(element.Error());
    }

    auto name = element.Value().ReadText("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto repeated = IsRepeated(goals, index, name.Value());
    if (!repeated) {
        return Result<void>::Failure(repeated.Error());
    }

    if (repeated.Value()) {
        return Result<void>::Success();
    }

    IkGoalPinSettings settings;
    if (auto read = ReadGoalFields(element.Value(), settings); !read) {
        return read;
    }

    return AddGoalPins(pins, name.Value(), settings);
}

} // namespace ik_rig_node_settings

Result<void> ReadIkRigNodeSettings(AnimationSettingsReader& reader,
                                   IkRigNodeSettings& out) noexcept {
    auto rig = reader.ReadReference("rig", AnimationReferenceKind::NodeAsset);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    out.rig = rig.Value();
    animation_nodes::AnimationPropertyFields fields(reader.Properties());
    fields.Bool("startsFromReferencePose", out.startsFromReferencePose);
    animation_nodes::ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (auto read = animation_nodes::ReadWeight(reader, out.weight); !read) {
        return read;
    }

    return ik_rig_node_settings::ReadGoals(reader, out.goals);
}

Result<void> DescribeIkRigPins(nodegraph::NodePropertyReader& properties,
                               AnimationNodePinList& pins) noexcept {
    using namespace ik_rig_node_settings;
    auto fromReference = properties.ReadBool("startsFromReferencePose", false);
    if (!fromReference) {
        return Result<void>::Failure(fromReference.Error());
    }

    if (!fromReference.Value()) {
        if (auto added = pins.Add(AnimationInputPin("Source", AnimationPinType::Pose)); !added) {
            return added;
        }
    }

    auto described = animation_nodes::DescribeWeightPin(properties, DefaultWeight, pins);
    if (!described) {
        return described;
    }

    auto goals = OpenGoals(properties);
    if (!goals) {
        return Result<void>::Failure(goals.Error());
    }

    for (usize index = 0; index < goals.Value().Count(); ++index) {
        if (auto added = DescribeGoal(goals.Value(), index, pins); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
