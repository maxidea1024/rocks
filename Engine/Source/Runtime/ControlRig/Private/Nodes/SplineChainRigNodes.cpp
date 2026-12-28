#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigChain.h"
#include "RigChainPath.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigPropertyFields.h"
#include "RigScratch.h"
#include "RigSplinePath.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigSplineConstraintProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 사슬의 자리와 회전을 스플라인에서 가져오는 노드다(Docs/Design/ControlRig 15.5절).
namespace rocks::rig_nodes {

namespace spline_chain_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ConstraintPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigArrayPin(RigInputPin("Spline", Type::Transform)),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3, Vec3d(0.0, 0.0, 1.0)), "Secondary Axis"),
    Labeled(RigInputPin("InitialLengths", Type::Bool, true), "Initial Lengths"),
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

using Settings = RigSplineConstraintProperties;

Result<void> ReadSettings(RigSettingsReader& reader, Settings& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Enum("alignment", RigChainAlignment::Front, out.alignment)
        .Enum("ratioBy", RigSplineRatio::Length, out.ratioBy)
        .Finish();
}

// 요소 하나가 놓일 자리다.
struct SplinePlace {
    Vec3d position;
    double ratio = 0.0;
};

SplinePlace PlaceOf(const Settings& chosen, const RigSplinePath& path, const RigSplineRange& range,
                    const RigChainPath& chain, usize index) noexcept {
    const bool isByLength = chosen.ratioBy == RigSplineRatio::Length;
    if (chosen.alignment == RigChainAlignment::Stretched) {
        const double part = chain.RatioOf(index);
        const double ratio =
            part >= 1.0 ? range.maximum : math::Lerp(range.minimum, range.maximum, part);
        const double place = isByLength ? path.RatioAtPart(ratio) : ratio;
        return SplinePlace{path.At(place), place};
    }

    const double start =
        isByLength ? range.minimum * path.Length() : path.DistanceAt(range.minimum);
    const double end = isByLength ? range.maximum * path.Length() : path.DistanceAt(range.maximum);
    const double distance = start + chain.distances[index];
    if (distance <= end) {
        const double ratio = path.RatioAt(distance);
        return SplinePlace{path.At(ratio), ratio};
    }

    const double ratio = isByLength ? path.RatioAtPart(range.maximum) : range.maximum;
    return SplinePlace{path.At(ratio) + path.DirectionAt(ratio) * (distance - end), ratio};
}

void ExecuteConstraint(RigExecutionContext& context, const void* settings, Inputs inputs,
                       Outputs) noexcept {
    const auto& chosen = *static_cast<const Settings*>(settings);
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    double weight = 0.0;
    RigSplineRange range;
    RigSplinePath path;
    RigAimAxes axes;
    if (!ReadWeight(context, inputs[7], weight) || !HasEnoughItems(context, items, 2) ||
        !ReadSamples(context, inputs[1], path.samples) ||
        !range.Read(context, inputs[2], inputs[3]) ||
        !ReadAimAxes(context, inputs[4], inputs[5], axes) || !context.Spend(count * 4)) {
        return;
    }

    RigChain chain;
    RigChainPath chainPath;
    Span<Transform3d> reversed;
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count},
                      RigScratchPart{chainPath.distances, count},
                      RigScratchPart{path.distances, path.samples.Size()},
                      RigScratchPart{reversed, range.isReversed ? path.samples.Size() : 0}) ||
        !FindChain(context, items, chain.elements) || !path.MeasureForChain(context, reversed)) {
        return;
    }

    chain.Load(context.Hierarchy());
    if (inputs[6].Get<bool>()) {
        chainPath.MeasureRest(context.Hierarchy(), chain.elements);
    } else {
        chainPath.Measure(chain.before);
    }

    const Quatd turn = TurnFromFrame(axes);
    for (usize index = 0; index < count; ++index) {
        const SplinePlace place = PlaceOf(chosen, path, range, chainPath, index);
        Transform3d frame;
        if (!path.ReadFrame(context, place.ratio, frame)) {
            return;
        }

        chain.after[index].translation = place.position;
        chain.after[index].rotation = NormalizedRigRotation(frame.rotation * turn);
    }

    chain.Write(context, weight, ReadChildMotion(inputs[8]));
}

constexpr RigNodeType Nodes[] = {
    WithSettings<Settings, &ReadSettings>(WithProperties(
        ExecutionNode("Rig.SplineConstraint", "Spline Constraint", "Hierarchy|Chain",
                      ConstraintPins, &ExecuteConstraint,
                      "Curve Spine Tail Tentacle Rope Attach Follow",
                      "Places a chain on a spline and turns the items like the samples of the "
                      "spline. The primary axis points along the spline and the secondary axis "
                      "along the Z axis of the samples. Front keeps the distances along the "
                      "spline and goes on in a straight line where it ends. Items look along the "
                      "spline and not at the next item. For chains with few items, Fit Chain On "
                      "Spline looks better."),
        &GeneratedType<RigSplineConstraintProperties>::Schema, nullptr)),
};

} // namespace

} // namespace spline_chain_rig_nodes_file

Span<const RigNodeType> SplineChainNodes() noexcept {
    return spline_chain_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
