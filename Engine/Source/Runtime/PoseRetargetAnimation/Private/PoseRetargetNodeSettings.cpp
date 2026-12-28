#include "PoseRetargetNodeSettings.h"

#include <AnimationGraph/Nodes/AnimationNamedRows.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <PoseRetargetAnimation/AnimationRetargetValuePin.generated.h>
#include <PoseRetargetAnimation/AnimationRetargetValuePin.h>
#include <PoseRetargetAnimation/PoseRetargetNodeKeys.h>

namespace rocks {

namespace pose_retarget_node_settings {

// 자세의 입력과 출력, Grounded다.
inline constexpr uint32 OtherPins = 3;
static_assert(MaxRetargetValuePins + OtherPins <= AnimationNodePinList::MaxPins);

Result<nodegraph::NodePropertyList> OpenValues(nodegraph::NodePropertyReader& properties) noexcept {
    auto values = properties.OpenStructArray("gameValues",
                                             GeneratedType<AnimationRetargetValuePin>::Schema());
    if (values && values.Value().Count() > MaxRetargetValuePins) {
        return Result<nodegraph::NodePropertyList>::Failure(ErrorCode::InvalidArgument);
    }

    return values;
}

Result<void> ReadKind(nodegraph::NodePropertyReader& properties,
                      RetargetGameValueKind& out) noexcept {
    animation_nodes::AnimationPropertyFields fields(properties);
    fields.Enum("kind", RetargetGameValueKindCount, out);
    return fields.Finish();
}

Result<void> ReadValues(AnimationSettingsReader& reader,
                        Span<const RetargetValuePinSettings>& out) noexcept {
    auto opened = OpenValues(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto made = reader.NewArray<RetargetValuePinSettings>(opened.Value().Count());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const Span<RetargetValuePinSettings> values = made.Value();
    for (usize index = 0; index < values.Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        AnimationSettingsReader row = reader.Nested(element.Value());
        const Span<const RetargetValuePinSettings> before = values.Left(index);
        auto name = animation_nodes::ReadRowName(row, before);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        values[index].name = name.Value();
        if (auto read = ReadKind(row.Properties(), values[index].kind); !read) {
            return read;
        }
    }

    out = values;
    return Result<void>::Success();
}

AnimationPinType PinTypeOf(RetargetGameValueKind kind) noexcept {
    switch (kind) {
    case RetargetGameValueKind::Number:
        return AnimationPinType::Float;
    case RetargetGameValueKind::Bool:
        return AnimationPinType::Bool;
    case RetargetGameValueKind::Vector:
    case RetargetGameValueKind::Rotation:
        return AnimationPinType::Vec3;
    }

    return AnimationPinType::Float;
}

Result<void> DescribeValue(nodegraph::NodePropertyList& values, usize index,
                           AnimationNodePinList& pins) noexcept {
    auto name = animation_nodes::ReadPinRowName(values, index);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto element = values.Element(index);
    if (!element) {
        return Result<void>::Failure(element.Error());
    }

    auto kind = RetargetGameValueKind::Number;
    if (auto read = ReadKind(element.Value(), kind); !read) {
        return read;
    }

    auto key = pins.JoinText("Value.", name.Value());
    return key ? pins.Add(AnimationInputPin(key.Value(), PinTypeOf(kind)))
               : Result<void>::Failure(key.Error());
}

} // namespace pose_retarget_node_settings

Result<void> ReadPoseRetargetNodeSettings(AnimationSettingsReader& reader,
                                          PoseRetargetNodeSettings& out) noexcept {
    auto retarget = reader.ReadReference("retarget", AnimationReferenceKind::NodeAsset);
    if (!retarget) {
        return Result<void>::Failure(retarget.Error());
    }

    out.retarget = retarget.Value();
    animation_nodes::AnimationPropertyFields fields(reader.Properties());
    fields.Enum("sourceMode", RetargetSourceModeCount, out.sourceMode);
    fields.Bool("groundedPin", out.groundedPin);
    animation_nodes::ReadMaxLod(fields, out.maxLod);
    fields.Integer32("ikMaxLod", animation_nodes::EveryLod, NumericLimits<int32>::Max(),
                     out.ikMaxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return pose_retarget_node_settings::ReadValues(reader, out.values);
}

Result<void> DescribePoseRetargetPins(nodegraph::NodePropertyReader& properties,
                                      AnimationNodePinList& pins) noexcept {
    using namespace pose_retarget_node_settings;
    auto sourceMode = RetargetSourceMode::ParentMesh;
    bool groundedPin = false;
    animation_nodes::AnimationPropertyFields fields(properties);
    fields.Enum("sourceMode", RetargetSourceModeCount, sourceMode);
    fields.Bool("groundedPin", groundedPin);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (sourceMode == RetargetSourceMode::InputPose) {
        if (auto added = pins.Add(AnimationInputPin("Source", AnimationPinType::Pose)); !added) {
            return added;
        }
    }

    if (groundedPin) {
        auto added = pins.Add(AnimationInputPin("Grounded", AnimationPinType::Bool,
                                                AnimationValueSlot::FromBool(true)));
        if (!added) {
            return added;
        }
    }

    auto values = OpenValues(properties);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    for (usize index = 0; index < values.Value().Count(); ++index) {
        if (auto added = DescribeValue(values.Value(), index, pins); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
