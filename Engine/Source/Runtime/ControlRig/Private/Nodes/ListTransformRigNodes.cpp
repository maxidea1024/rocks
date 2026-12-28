#include "BuiltInRigNodes.h"
#include "RigEase.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigScratch.h"
#include "RigSpatialMath.h"
#include "RigTransformWrite.h"

#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigModifyTransformsProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

// 여러 요소를 한꺼번에 돌리고 고치는 노드다(Docs/Design/ControlRig 14.1절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin DistributePins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    RigArrayPin(RigInputPin("Rotations", Type::Quaternion)),
    RigArrayPin(RigInputPin("Ratios", Type::Float)),
    RigEnumPin("Ease", RigEaseType::Linear),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin ModifyPins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    RigArrayPin(RigInputPin("Values", Type::Transform)),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};

// 목록의 어느 자리에 놓은 회전이다.
struct RotationStop {
    Quatd rotation;
    double ratio = 0.0;
    usize item = 0;
};

// count개를 고르게 놓을 때 index의 비율이다. 하나뿐이면 0이다.
double EvenRatio(usize index, usize count) noexcept {
    return count > 1 ? static_cast<double>(index) / static_cast<double>(count - 1) : 0.0;
}

// 회전과 비율을 비율의 차례로 놓는다. 같은 비율이면 배열에서 뒤의 것만 남긴다. 남은 수이고, 0이면
// 오류를 알렸다.
usize ReadStops(RigNodeContext& context, Span<const Quatd> rotations, Span<const double> ratios,
                Span<RotationStop> stops) noexcept {
    for (usize index = 0; index < rotations.Size(); ++index) {
        RotationStop stop;
        stop.item = index;
        stop.ratio = ratios.IsEmpty() ? EvenRatio(index, rotations.Size()) : ratios[index];
        if (!math::IsFinite(stop.ratio)) {
            context.Fail(RigNodeError::NotFinite);
            return 0;
        }

        if (!ReadRotation(context, rotations[index], stop.rotation)) {
            return 0;
        }

        stop.ratio = math::Clamp(stop.ratio, 0.0, 1.0);
        stops[index] = stop;
    }

    algo::Sort(stops, [](const RotationStop& left, const RotationStop& right) noexcept {
        return left.ratio != right.ratio ? left.ratio < right.ratio : left.item < right.item;
    });
    usize count = 0;
    for (usize index = 0; index < stops.Size(); ++index) {
        if (index + 1 == stops.Size() || stops[index + 1].ratio != stops[index].ratio) {
            stops[count++] = stops[index];
        }
    }

    return count;
}

// 비율이 ratio인 곳의 회전이다. 양쪽 끝의 밖은 끝의 것이다. next는 앞에서 찾은 자리이고, ratio가
// 커지는 차례로 불러야 한다.
Quatd RotationAt(Span<const RotationStop> stops, double ratio, RigEaseType ease,
                 usize& next) noexcept {
    while (next < stops.Size() && stops[next].ratio <= ratio) {
        ++next;
    }

    if (next == 0 || next == stops.Size()) {
        return stops[next == 0 ? 0 : next - 1].rotation;
    }

    const RotationStop& before = stops[next - 1];
    const RotationStop& after = stops[next];
    const double part = (ratio - before.ratio) / (after.ratio - before.ratio);
    return MixedRotation(before.rotation, after.rotation, EaseRatio(ease, part));
}

void ExecuteDistribute(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const Quatd> rotations = inputs[1].Values<Quatd>();
    const Span<const double> ratios = inputs[2].Values<double>();
    double weight = 0.0;
    RigEaseType ease = RigEaseType::Linear;
    if (!ReadWeight(context, inputs[4], weight) || !ReadEase(context, inputs[3], ease)) {
        return;
    }

    if (!ratios.IsEmpty() && ratios.Size() != rotations.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const usize count = items.Size();
    Span<RigTransformWrite> writes;
    Span<RotationStop> stops;
    if (count == 0 || rotations.IsEmpty() ||
        !context.Spend((static_cast<uint64>(count) + rotations.Size()) * 2) ||
        !SplitScratch(context, RigScratchPart{writes, count},
                      RigScratchPart{stops, rotations.Size()})) {
        return;
    }

    const usize stopCount = ReadStops(context, rotations, ratios, stops);
    if (stopCount == 0) {
        return;
    }

    const RigElementWriter writer(context, RigSpace::Local, RigPoseKind::Current,
                                  ReadChildMotion(inputs[5]));
    usize next = 0;
    usize used = 0;
    for (usize item = 0; item < count; ++item) {
        const Quatd turn = RotationAt(stops.Left(stopCount), EvenRatio(item, count), ease, next);
        const uint32 element = FindPlacedElement(context, items[item]);
        if (element == RigHierarchy::NoElement) {
            continue;
        }

        const Transform3d before = writer.Read(element);
        Transform3d target = before;
        target.rotation = before.rotation * turn;
        if (NormalizeTarget(context, element, target)) {
            writes[used++] =
                RigTransformWrite{weight < 1.0 ? BlendTransforms(before, target, weight) : target,
                                  Rotator<double>(), element, static_cast<uint32>(item), 0};
        }
    }

    WriteAll(context.Hierarchy(), writer, writes.Left(used));
}

Result<void> ReadSettings(RigSettingsReader& reader, RigModifyTransformsProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Enum("mode", RigModifyMode::AdditiveGlobal, out.mode)
        .Finish();
}

// before에서 value를 weight만큼 쓴 것이다. 더하는 것은 value를 먼저 줄인 뒤 더한다.
Transform3d Modified(RigModifyMode mode, const Transform3d& before, const Transform3d& value,
                     double weight) noexcept {
    if (mode == RigModifyMode::OverrideLocal || mode == RigModifyMode::OverrideGlobal) {
        return weight < 1.0 ? BlendTransforms(before, value, weight) : value;
    }

    const Transform3d added = weight < 1.0 ? BlendTransforms(Transform3d(), value, weight) : value;
    return mode == RigModifyMode::AdditiveLocal ? PlacedIn(added, before) : PlacedIn(before, added);
}

void ExecuteModify(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs) noexcept {
    const RigModifyMode mode = static_cast<const RigModifyTransformsProperties*>(settings)->mode;
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const Transform3d> values = inputs[1].Values<Transform3d>();
    double weight = 0.0;
    if (!ReadWeight(context, inputs[2], weight)) {
        return;
    }

    if (items.Size() != values.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const usize count = items.Size();
    if (count == 0 || !context.Spend(static_cast<uint64>(count) * 2)) {
        return;
    }

    const Span<RigTransformWrite> writes = context.Scratch<RigTransformWrite>(count);
    if (writes.Size() != count) {
        return;
    }

    const bool isLocal =
        mode == RigModifyMode::OverrideLocal || mode == RigModifyMode::AdditiveLocal;
    const RigElementWriter writer(context, isLocal ? RigSpace::Local : RigSpace::Global,
                                  RigPoseKind::Current, ReadChildMotion(inputs[3]));
    usize used = 0;
    for (usize item = 0; item < count; ++item) {
        const uint32 element = FindPlacedElement(context, items[item]);
        Transform3d value = values[item];
        if (element == RigHierarchy::NoElement || !NormalizeTarget(context, element, value)) {
            continue;
        }

        Transform3d target = Modified(mode, writer.Read(element), value, weight);
        if (NormalizeTarget(context, element, target)) {
            writes[used++] =
                RigTransformWrite{target, Rotator<double>(), element, static_cast<uint32>(item), 0};
        }
    }

    WriteAll(context.Hierarchy(), writer, writes.Left(used));
}

constexpr RigNodeType Nodes[] = {
    ExecutionNode("Rig.DistributeRotation", "Distribute Rotation", "Hierarchy|Chain",
                  DistributePins, &ExecuteDistribute, "Spread Bend Curl Spine Tail Finger Chain",
                  "Turns each item by a rotation between the given ones. The first item is at "
                  "ratio 0 and the last is at 1. Without ratios, the rotations are spread "
                  "evenly. Each rotation is in the space of the item it turns."),
    WithSettings<RigModifyTransformsProperties, &ReadSettings>(WithProperties(
        ExecutionNode("Rig.ModifyTransforms", "Modify Transforms", "Hierarchy|Transform",
                      ModifyPins, &ExecuteModify, "Add Additive Offset Override Set Array Bones",
                      "Changes many items at once, each by the value at the same index. Override "
                      "replaces the transform and Additive moves the item from where it is. Does "
                      "nothing when the arrays have different lengths."),
        &GeneratedType<RigModifyTransformsProperties>::Schema, nullptr)),
};

} // namespace

Span<const RigNodeType> ListTransformNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
