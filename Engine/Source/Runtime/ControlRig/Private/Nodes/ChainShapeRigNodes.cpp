#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigChain.h"
#include "RigChainPath.h"
#include "RigEase.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigScratch.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

// 사슬을 비틀고 밀고 재는 노드다(Docs/Design/ControlRig 14.1절).
namespace rocks::rig_nodes {

namespace chain_shape_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin TwistPins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    Labeled(RigInputPin("TwistAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Twist Axis"),
    Labeled(RigInputPin("PoleAxis", Type::Vec3, Vec3d(0.0, 1.0, 0.0)), "Pole Axis"),
    RigEnumPin("Ease", RigEaseType::Linear),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SlidePins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    Labeled(RigInputPin("SlideAmount", Type::Float), "Slide Amount"),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin InfoPins[] = {
    ItemsPin,
    RigInputPin("Ratio", Type::Float),
    RigInputPin("Initial", Type::Bool),
    RigOutputPin("Transform", Type::Transform),
    RigOutputPin("Length", Type::Float),
    RigOutputPin("Distance", Type::Float),
    RigOutputPin("Stretch", Type::Float),
    RigOutputPin("Segment", Type::Int),
    Labeled(RigOutputPin("SegmentStart", Type::Element), "Segment Start"),
    Labeled(RigOutputPin("SegmentEnd", Type::Element), "Segment End"),
    Labeled(RigOutputPin("SegmentLength", Type::Float), "Segment Length"),
    Labeled(RigOutputPin("SegmentRatio", Type::Float), "Segment Ratio"),
    Labeled(RigOutputPin("SegmentStretch", Type::Float), "Segment Stretch"),
};

// 비틀림 축과 극 축을 읽는다. 둘이 나란하면 비틀린 정도를 잴 수 없어 InvalidValue다.
bool ReadTwistAxes(RigNodeContext& context, Inputs inputs, Vec3d& twist, Vec3d& pole) noexcept {
    if (!ReadAimAxis(context, inputs[1], twist) || !ReadAimAxis(context, inputs[2], pole)) {
        return false;
    }

    if (Cross(twist, pole).Length() <= NearlyZeroLength) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return true;
}

void ExecuteTwist(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    double weight = 0.0;
    Vec3d twist;
    Vec3d pole;
    RigEaseType ease = RigEaseType::Linear;
    if (!ReadWeight(context, inputs[4], weight) || !HasEnoughItems(context, items, 3) ||
        !ReadTwistAxes(context, inputs, twist, pole) || !ReadEase(context, inputs[3], ease)) {
        return;
    }

    RigChain chain;
    RigChainPath path;
    Span<Vec3d> axes;
    Span<Vec3d> references;
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{path.distances, count}, RigScratchPart{axes, count},
                      RigScratchPart{references, count}) ||
        !FindChain(context, items, chain.elements)) {
        return;
    }

    chain.Load(context.Hierarchy());
    path.Measure(chain.before);
    if (path.Length() <= NearlyZeroLength) {
        return;
    }

    // 처음 요소의 극 방향을 비틀지 않고 끝까지 옮긴다. 옮겨 온 것이 그 요소의 비틀림 0이다.
    for (usize index = 0; index < count; ++index) {
        axes[index] = chain.before[index].rotation.RotateVector(twist);
        references[index] = index == 0 ? chain.before[0].rotation.RotateVector(pole)
                                       : RotationBetweenNormals(axes[index - 1], axes[index])
                                             .RotateVector(references[index - 1]);
    }

    const double total = ik_math::AngleAround(axes[count - 1], references[count - 1],
                                              chain.before[count - 1].rotation.RotateVector(pole));
    for (usize index = 1; index + 1 < count; ++index) {
        const Quatd& before = chain.before[index].rotation;
        const double wanted = total * EaseRatio(ease, path.RatioOf(index));
        const double current =
            ik_math::AngleAround(axes[index], references[index], before.RotateVector(pole));
        const double turn = math::UnwindRadians(wanted - current) * weight;
        chain.after[index].rotation =
            NormalizedRigRotation(RotationAround(axes[index], turn) * before);
    }

    // 자리는 바뀌지 않는다. 끝은 앞 요소를 따라 돌았으므로 제자리에 다시 놓는다.
    const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current,
                                  ReadChildMotion(inputs[5]));
    for (usize index = 1; index < count; ++index) {
        writer.Write(chain.elements[index], chain.after[index], RigPoseKind::Current);
    }
}

// 요소의 앞이다. 다음 요소로 가는 쪽이고, 마지막이면 앞 요소에서 오는 쪽이다. 겹쳐 있으면
// distance에서 line이 가는 쪽이다.
Vec3d ForwardOf(Span<const Transform3d> places, usize index, Span<const Transform3d> line,
                const RigChainPath& path, double distance) noexcept {
    const usize start = index + 1 < places.Size() ? index : index - 1;
    const Vec3d forward = places[start + 1].translation - places[start].translation;
    if (forward.Length() > NearlyZeroLength) {
        return forward;
    }

    const usize segment = path.SegmentAt(distance);
    return line[segment + 1].translation - line[segment].translation;
}

void ExecuteSlide(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    double weight = 0.0;
    double amount = 0.0;
    if (!ReadWeight(context, inputs[2], weight) || !HasEnoughItems(context, items, 2) ||
        !ReadFinite(context, inputs[1], amount) || !context.Spend(count * count / 8)) {
        return;
    }

    RigChain chain;
    RigChainPath path;
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count},
                      RigScratchPart{path.distances, count}) ||
        !FindChain(context, items, chain.elements)) {
        return;
    }

    chain.Load(context.Hierarchy());
    path.Measure(chain.before);
    const double shift = amount * path.Length();
    if (path.Length() <= NearlyZeroLength || shift == 0.0) {
        return;
    }

    const auto slide = [&](usize index) noexcept {
        return math::Clamp(path.distances[index] - shift, 0.0, path.Length());
    };
    for (usize index = 0; index < count; ++index) {
        const double distance = slide(index);
        const usize segment = path.SegmentAt(distance);
        const Transform3d place = BlendTransforms(chain.before[segment], chain.before[segment + 1],
                                                  path.RatioIn(segment, distance));
        chain.after[index].translation = place.translation;
        chain.after[index].scale = place.scale;
    }

    for (usize index = 0; index < count; ++index) {
        const Vec3d from =
            ForwardOf(chain.before, index, chain.before, path, path.distances[index]);
        const Vec3d to = ForwardOf(chain.after, index, chain.before, path, slide(index));
        chain.after[index].rotation = NormalizedRigRotation(ik_math::RotationBetween(from, to) *
                                                            chain.before[index].rotation);
    }

    chain.Write(context, weight, ReadChildMotion(inputs[3]));
}

// 지금 길이가 처음의 몇 배인지다. 처음 길이가 없으면 1이다.
double StretchOf(double length, double initial) noexcept {
    return initial > NearlyZeroLength ? length / initial : 1.0;
}

void EvaluateInfo(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    double ratio = 0.0;
    Span<uint32> elements;
    Span<Transform3d> places;
    Span<Transform3d> initial;
    RigChainPath path;
    RigChainPath rest;
    if (!HasEnoughItems(context, items, 1) || !ReadFinite(context, inputs[1], ratio) ||
        !SplitScratch(context, RigScratchPart{elements, count}, RigScratchPart{places, count},
                      RigScratchPart{initial, count}, RigScratchPart{path.distances, count},
                      RigScratchPart{rest.distances, count}) ||
        !FindChain(context, items, elements)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const RigPoseKind pose = ReadPose(inputs[2]);
    for (usize index = 0; index < count; ++index) {
        places[index] = hierarchy.Transform(elements[index], RigSpace::Global, pose);
        initial[index] =
            hierarchy.Transform(elements[index], RigSpace::Global, RigPoseKind::Initial);
    }

    path.Measure(places);
    rest.Measure(initial);
    const double distance = math::Clamp(ratio, 0.0, 1.0) * path.Length();
    const usize segment = path.SegmentAt(distance);
    const usize next = math::Min(segment + 1, count - 1);
    const double part = path.RatioIn(segment, distance);
    const double length = path.distances[next] - path.distances[segment];
    WriteTransform(context, BlendTransforms(places[segment], places[next], part), outputs[0]);
    WriteNumber(context, path.Length(), false, outputs[1]);
    WriteNumber(context, distance, false, outputs[2]);
    WriteNumber(context, StretchOf(path.Length(), rest.Length()), false, outputs[3]);
    outputs[4].Get<int32>() = static_cast<int32>(segment);
    outputs[5].Get<RigElementRef>() =
        RigElementRef{hierarchy.Key(elements[segment]), elements[segment]};
    outputs[6].Get<RigElementRef>() = RigElementRef{hierarchy.Key(elements[next]), elements[next]};
    WriteNumber(context, length, false, outputs[7]);
    WriteNumber(context, part, false, outputs[8]);
    WriteNumber(context, StretchOf(length, rest.distances[next] - rest.distances[segment]), false,
                outputs[9]);
}

constexpr StringView Category = "Hierarchy|Chain";

constexpr RigNodeType Nodes[] = {
    ExecutionNode("Rig.TwistBones", "Twist Bones", Category, TwistPins, &ExecuteTwist,
                  "Roll Forearm Spread Distribute Chain",
                  "Spreads the twist of the last item over the items before it. The twist is how "
                  "far the pole axis of the last item is turned around the twist axis from the "
                  "pole axis of the first. The first and the last items do not move."),
    ExecutionNode("Rig.SlideChain", "Slide Chain", Category, SlidePins, &ExecuteSlide,
                  "Move Along Tail Tentacle Rope",
                  "Slides the items along the line through the chain. An amount of 1 is the whole "
                  "length. A positive amount slides toward the first item and a negative amount "
                  "slides toward the last. Items stop at the ends of the line."),
    PureNode("Rig.ChainInfo", "Chain Info", Category, InfoPins, &EvaluateInfo,
             "Length Stretch Distance Measure Position Along",
             "Measures a chain and returns the transform at a ratio of its length. Stretch is the "
             "current length divided by the initial length. The segment is the part between two "
             "items that contains the ratio."),
};

} // namespace

} // namespace chain_shape_rig_nodes_file

Span<const RigNodeType> ChainShapeNodes() noexcept {
    return chain_shape_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
