#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigChain.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigScratch.h"
#include "RigSpatialMath.h"
#include "RigSplineBuilder.h"
#include "RigSplinePath.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigMakeSplineProperties.generated.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigPointsFromChainProperties.generated.h>
#include <ControlRig/RigSampleSplineProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 스플라인을 만들고 읽는 노드다(Docs/Design/ControlRig 15장).
namespace rocks::rig_nodes {

namespace spline_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin SplineInput = RigArrayPin(RigInputPin("Spline", Type::Transform));

Result<void> ReadMakeProperties(nodegraph::NodePropertyReader& properties,
                                RigMakeSplineProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("pointType", RigSplinePointType::Vec3, out.pointType)
        .Enum("splineType", RigSplineType::BSpline, out.splineType)
        .Bool("isClosed", out.isClosed)
        .Enum("frames", RigSplineFrames::Carried, out.frames)
        .Bool("limitsLength", out.limitsLength)
        .Finish();
}

Result<void> ReadMakeSettings(RigSettingsReader& reader, RigMakeSplineProperties& out) noexcept {
    return ReadMakeProperties(reader.Properties(), out);
}

Result<void> DescribeMake(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    RigMakeSplineProperties chosen;
    if (auto read = ReadMakeProperties(properties, chosen); !read) {
        return read;
    }

    const Type type =
        chosen.pointType == RigSplinePointType::Transform ? Type::Transform : Type::Vec3;
    const RigNodePin first[] = {
        RigArrayPin(RigInputPin("Points", type)),
        Labeled(RigInputPin("SamplesPerSegment", Type::Int, 16), "Samples Per Segment"),
    };
    if (auto added = AddPins(pins, first); !added) {
        return added;
    }

    if (chosen.limitsLength) {
        const RigNodePin limits[] = {
            Labeled(RigArrayPin(RigInputPin("RestPoints", type)), "Rest Points"),
            RigInputPin("Compression", Type::Float),
            RigInputPin("Stretch", Type::Float),
        };
        if (auto added = AddPins(pins, limits); !added) {
            return added;
        }
    }

    return pins.Add(RigArrayPin(RigOutputPin("Spline", Type::Transform)));
}

// 조절점을 옮겨 담는다. 길이는 같아야 한다. 거짓이면 오류를 알렸다.
bool ReadPoints(RigNodeContext& context, const RigValueView& value,
                Span<Transform3d> out) noexcept {
    for (usize index = 0; index < out.Size(); ++index) {
        Transform3d point;
        if (value.Type() == Type::Vec3) {
            point.translation = value.Values<Vec3d>()[index];
        } else if (!ReadTransform(context, value.Values<Transform3d>()[index], point)) {
            return false;
        }

        if (!point.translation.IsFinite() || !point.scale.IsFinite()) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }

        out[index] = point;
    }

    return true;
}

// 결과에 유한하지 않은 것이 있으면 NotFinite를 알리고 비운다.
void RefuseNotFinite(RigNodeContext& context, const RigValueSlot& output) noexcept {
    for (const Transform3d& value : output.Values<Transform3d>()) {
        if (!value.translation.IsFinite() || !value.scale.IsFinite() ||
            !value.rotation.IsFinite()) {
            output.Clear();
            context.Fail(RigNodeError::NotFinite);
            return;
        }
    }
}

void EvaluateMake(RigNodeContext& context, const void* settings, Inputs inputs,
                  Outputs outputs) noexcept {
    const auto& chosen = *static_cast<const RigMakeSplineProperties*>(settings);
    const uint32 count = inputs[0].AsArray().Count();
    const uint32 least =
        chosen.isClosed ? RigPointCurve::MinClosedPoints : RigPointCurve::MinOpenPoints;
    if (count < least || (chosen.limitsLength && inputs[2].AsArray().Count() != count)) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    RigSplineBuilder builder;
    builder.samplesPerSegment = static_cast<uint32>(math::Clamp(inputs[1].Get<int32>(), 1, 64));
    const uint32 segments = chosen.isClosed ? count : count - 1;
    if (count > RigSplineBuilder::MaxPoints ||
        segments * builder.samplesPerSegment + 1 > RigSplineBuilder::MaxSamples) {
        context.Fail(RigNodeError::LimitExceeded);
        return;
    }

    double compression = 0.0;
    double stretch = 0.0;
    if (chosen.limitsLength && (!ReadFinite(context, inputs[3], compression) ||
                                !ReadFinite(context, inputs[4], stretch))) {
        return;
    }

    const uint32 sampleCount = segments * builder.samplesPerSegment + 1;
    const usize restCount = chosen.limitsLength ? count : 0;
    Span<Transform3d> points;
    Span<Transform3d> rest;
    if (!context.Spend(chosen.limitsLength ? sampleCount * 2 : sampleCount) ||
        !SplitScratch(context, RigScratchPart{points, count}, RigScratchPart{rest, restCount},
                      RigScratchPart{builder.slopes, sampleCount}) ||
        !ReadPoints(context, inputs[0], points) ||
        (chosen.limitsLength && !ReadPoints(context, inputs[2], rest)) ||
        !context.Resize(outputs[0], sampleCount)) {
        return;
    }

    builder.curve = RigPointCurve{points, chosen.splineType, chosen.isClosed};
    builder.samples = outputs[0].Values<Transform3d>();
    builder.Place();
    if (chosen.limitsLength) {
        builder.LimitLength(rest, compression, stretch);
    }

    builder.Turn(chosen.frames);
    RefuseNotFinite(context, outputs[0]);
}

constexpr RigNodePin SamplePins[] = {
    SplineInput,
    RigInputPin("Ratio", Type::Float),
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3, Vec3d(0.0, 0.0, 1.0)), "Secondary Axis"),
};
constexpr RigNodePin SampleUpPins[] = {
    RigInputPin("Up", Type::Vec3, Vec3d(0.0, 0.0, 1.0)),
    RigInputPin("Roll", Type::Float),
};
constexpr RigNodePin SampleResultPins[] = {
    RigOutputPin("Transform", Type::Transform),
    RigOutputPin("Tangent", Type::Vec3),
    RigOutputPin("U", Type::Float),
    RigOutputPin("Length", Type::Float),
};

Result<void> ReadSampleProperties(nodegraph::NodePropertyReader& properties,
                                  RigSampleSplineProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("ratioBy", RigSplineRatio::Length, out.ratioBy)
        .Enum("upKind", RigSplineUp::Position, out.upKind)
        .Finish();
}

Result<void> ReadSampleSettings(RigSettingsReader& reader,
                                RigSampleSplineProperties& out) noexcept {
    return ReadSampleProperties(reader.Properties(), out);
}

Result<void> DescribeSample(nodegraph::NodePropertyReader& properties,
                            RigNodePinList& pins) noexcept {
    RigSampleSplineProperties chosen;
    if (auto read = ReadSampleProperties(properties, chosen); !read) {
        return read;
    }

    if (chosen.upKind != RigSplineUp::Spline) {
        if (auto added = AddPins(pins, SampleUpPins); !added) {
            return added;
        }
    }

    return AddPins(pins, SampleResultPins);
}

void EvaluateSample(RigNodeContext& context, const void* settings, Inputs inputs,
                    Outputs outputs) noexcept {
    const auto& chosen = *static_cast<const RigSampleSplineProperties*>(settings);
    const bool usesUp = chosen.upKind != RigSplineUp::Spline;
    double ratio = 0.0;
    double roll = 0.0;
    RigAimAxes axes;
    RigAimGoal up;
    const RigTargetKind upKind =
        chosen.upKind == RigSplineUp::Position ? RigTargetKind::Position : RigTargetKind::Direction;
    if (!ReadFinite(context, inputs[1], ratio) ||
        !ReadAimAxes(context, inputs[2], inputs[3], axes) ||
        (usesUp &&
         (!ReadAimGoal(context, inputs[4], upKind, up) || !ReadFinite(context, inputs[5], roll)))) {
        return;
    }

    RigSplinePath path;
    if (!ReadSpline(context, inputs[0], path)) {
        return;
    }

    ratio = math::Clamp(ratio, 0.0, 1.0);
    if (chosen.ratioBy == RigSplineRatio::Length) {
        ratio = path.RatioAtPart(ratio);
    }

    Transform3d frame;
    if (!path.ReadFrame(context, ratio, frame)) {
        return;
    }

    const Vec3d tangent = path.DirectionAt(ratio).NormalizedOr(frame.rotation.GetAxisX());
    frame.translation = path.At(ratio);
    frame.rotation = NormalizedRigRotation(frame.rotation * TurnFromFrame(axes));
    if (usesUp) {
        frame.rotation = AimRotation(frame.rotation, frame.translation, axes,
                                     RigAimGoal{tangent, RigTargetKind::Direction}, up);
        frame.rotation =
            RotationAround(tangent, math::DegreesToRadians(roll * ratio)) * frame.rotation;
    }

    WriteTransform(context, frame, outputs[0]);
    WriteVector(context, tangent, outputs[1]);
    WriteNumber(context, ratio, false, outputs[2]);
    WriteNumber(context, path.DistanceAt(ratio), false, outputs[3]);
}

constexpr RigNodePin ClosestPins[] = {
    SplineInput,
    RigInputPin("Position", Type::Vec3),
    RigOutputPin("U", Type::Float),
    Labeled(RigOutputPin("ClosestPosition", Type::Vec3), "Closest Position"),
    RigOutputPin("Distance", Type::Float),
    RigOutputPin("Length", Type::Float),
};

void EvaluateClosest(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    const Vec3d position = inputs[1].Get<Vec3d>();
    if (!position.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    RigSplinePath path;
    if (!ReadSpline(context, inputs[0], path)) {
        return;
    }

    Vec3d closest = path.samples[0].translation;
    double distance = Distance(closest, position);
    double ratio = 0.0;
    double length = 0.0;
    for (usize segment = 0; segment + 1 < path.samples.Size(); ++segment) {
        const Vec3d& start = path.samples[segment].translation;
        const Vec3d& end = path.samples[segment + 1].translation;
        const Vec3d way = end - start;
        const double size = way.LengthSquared();
        const double part =
            size > 0.0 ? math::Clamp(Dot(position - start, way) / size, 0.0, 1.0) : 0.0;
        const Vec3d place = part >= 1.0 ? end : Lerp(start, end, part);
        const double gap = Distance(place, position);
        if (gap < distance) {
            closest = place;
            distance = gap;
            ratio = part >= 1.0 && segment + 2 == path.samples.Size()
                        ? 1.0
                        : (static_cast<double>(segment) + part) / path.Samples();
            length = math::Lerp(path.distances[segment], path.distances[segment + 1], part);
        }
    }

    WriteNumber(context, ratio, false, outputs[0]);
    WriteVector(context, closest, outputs[1]);
    WriteNumber(context, distance, false, outputs[2]);
    WriteNumber(context, length, false, outputs[3]);
}

constexpr RigNodePin LengthPins[] = {
    SplineInput,
    RigOutputPin("Length", Type::Float),
};

void EvaluateLength(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RigSplinePath path;
    if (ReadSpline(context, inputs[0], path)) {
        WriteNumber(context, path.Length(), false, outputs[0]);
    }
}

constexpr RigNodePin ChainPointPins[] = {
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigInputPin("Count", Type::Int, 4),
    RigInputPin("Initial", Type::Bool),
    RigArrayPin(RigOutputPin("Points", Type::Transform)),
};

Result<void> ReadChainPointSettings(RigSettingsReader& reader,
                                    RigPointsFromChainProperties& out) noexcept {
    return RigPropertyFields(reader.Properties()).Bool("isClosed", out.isClosed).Finish();
}

void EvaluateChainPoints(RigNodeContext& context, const void* settings, Inputs inputs,
                         Outputs outputs) noexcept {
    constexpr int32 MaxPoints = static_cast<int32>(RigSplineBuilder::MaxPoints);
    const auto& chosen = *static_cast<const RigPointsFromChainProperties*>(settings);
    const uint32 least =
        chosen.isClosed ? RigPointCurve::MinClosedPoints : RigPointCurve::MinOpenPoints;
    const uint32 count = static_cast<uint32>(
        math::Clamp(inputs[1].Get<int32>(), static_cast<int32>(least), MaxPoints));
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    Span<uint32> elements;
    Span<Transform3d> places;
    if (!HasEnoughItems(context, items, least) || !context.Spend(count) ||
        !SplitScratch(context, RigScratchPart{elements, items.Size()},
                      RigScratchPart{places, items.Size()}) ||
        !FindChain(context, items, elements) || !context.Resize(outputs[0], count)) {
        return;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        places[index] =
            context.Hierarchy().Transform(elements[index], RigSpace::Global, ReadPose(inputs[2]));
    }

    const RigPointCurve curve{places, RigSplineType::Hermite, chosen.isClosed};
    const uint32 segments = curve.SegmentCount();
    const Span<Transform3d> points = outputs[0].Values<Transform3d>();
    const uint32 steps = chosen.isClosed ? count : count - 1;
    for (uint32 index = 0; index < count; ++index) {
        // 나머지로 셈해, 요소에 닿는 점은 요소의 자리와 비트까지 같다.
        const uint32 walked = index * segments;
        const uint32 segment = math::Min(walked / steps, segments - 1);
        const double part = static_cast<double>(walked - segment * steps) / steps;
        Vec3d slope;
        points[index] = curve.Blended(segment, part);
        points[index].translation = curve.At(segment, part, slope);
    }

    RefuseNotFinite(context, outputs[0]);
}

constexpr RigNodeType Nodes[] = {
    WithSettings<RigMakeSplineProperties, &ReadMakeSettings>(WithProperties(
        PureNode("Rig.MakeSpline", "Make Spline", "Spline", {}, &EvaluateMake,
                 "Curve Hermite BSpline Points Transforms Loop Closed",
                 "Makes a spline from control points. The spline is an array of evenly numbered "
                 "samples whose X axis is the tangent. Up Axis turns the Y axis of the samples "
                 "to the Y axis of the points and flips where the tangent passes it. Carried "
                 "turns the first point only as far as the tangent turns. It does not flip along "
                 "the spline, but can flip between frames when the first tangent is opposite to "
                 "the X axis of the first point. Limit Length compares the distances between the "
                 "samples with a spline through Rest Points. A limit of zero is off."),
        &GeneratedType<RigMakeSplineProperties>::Schema, &DescribeMake)),
    WithSettings<RigSampleSplineProperties, &ReadSampleSettings>(WithProperties(
        PureNode("Rig.SampleSpline", "Sample Spline", "Spline", SamplePins, &EvaluateSample,
                 "Position Tangent Transform From Curve Parameter Length Percentage",
                 "Reads a spline at Ratio. The primary axis points along the spline and the "
                 "secondary axis along the Z axis of the samples, or along Up. Roll is in degrees "
                 "and grows from 0 at the start of the spline."),
        &GeneratedType<RigSampleSplineProperties>::Schema, &DescribeSample)),
    PureNode("Rig.ClosestOnSpline", "Closest On Spline", "Spline", ClosestPins, &EvaluateClosest,
             "Nearest Parameter Curve Project",
             "Finds the place on a spline that is closest to a position."),
    PureNode("Rig.SplineLength", "Spline Length", "Spline", LengthPins, &EvaluateLength,
             "Curve Distance", "Measures a spline from start to end."),
    WithSettings<RigPointsFromChainProperties, &ReadChainPointSettings>(WithProperties(
        PureNode("Rig.PointsFromChain", "Points From Chain", "Spline", ChainPointPins,
                 &EvaluateChainPoints, "Fit Curve Items Bones Make Spline",
                 "Reads evenly spaced control points from a curve through the items. Connect them "
                 "to Make Spline to get a spline that follows the chain."),
        &GeneratedType<RigPointsFromChainProperties>::Schema, nullptr)),
};

} // namespace

} // namespace spline_rig_nodes_file

Span<const RigNodeType> SplineNodes() noexcept {
    return spline_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
