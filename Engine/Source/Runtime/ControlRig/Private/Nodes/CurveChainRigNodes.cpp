#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigBezier.h"
#include "RigChain.h"
#include "RigChainPath.h"
#include "RigElementAccess.h"
#include "RigGoalPins.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigScratch.h"
#include "RigSplinePath.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigFitChainProperties.generated.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>

// 사슬을 곡선에 놓는 노드다(Docs/Design/ControlRig 14.1, 15.5절).
namespace rocks::rig_nodes {

namespace curve_chain_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin FitPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigInputPin("Start", Type::Vec3),
    Labeled(RigInputPin("StartControl", Type::Vec3), "Start Control"),
    Labeled(RigInputPin("EndControl", Type::Vec3), "End Control"),
    RigInputPin("End", Type::Vec3),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    RigInputPin("Samples", Type::Int, 12),
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3), "Secondary Axis"),
};
constexpr RigNodePin SplineFitPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigArrayPin(RigInputPin("Spline", Type::Transform)),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3), "Secondary Axis"),
    Labeled(RigInputPin("InitialLengths", Type::Bool, true), "Initial Lengths"),
};
constexpr RigNodePin PolePin = RigInputPin("Pole", Type::Vec3);
constexpr RigNodePin PoleSpacePin = Labeled(RigInputPin("PoleSpace", Type::Element), "Pole Space");
constexpr RigNodePin FitLastPins[] = {
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigFitChainProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("alignment", RigChainAlignment::Front, out.alignment)
        .Enum("poleKind", RigTargetKind::Direction, out.poleKind)
        .Bool("isPoleInSpace", out.isPoleInSpace)
        .Finish();
}

Result<void> ReadSettings(RigSettingsReader& reader, RigFitChainProperties& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

Result<void> DescribeFit(nodegraph::NodePropertyReader& properties, RigNodePinList& pins) noexcept {
    RigFitChainProperties chosen;
    if (auto read = ReadProperties(properties, chosen); !read) {
        return read;
    }

    if (auto added = AddGoalPins(pins, PolePin, PoleSpacePin, chosen.isPoleInSpace); !added) {
        return added;
    }

    return AddPins(pins, FitLastPins);
}

// 곡선에서 쓸 구간이다. from에서 to까지이고 길이의 비율이다.
struct CurveRange {
    RigBezier curve;
    double from = 0.0;
    double to = 1.0;
};

// 네 점과 구간을 읽는다. 거짓이면 오류를 알렸다.
bool ReadCurve(RigNodeContext& context, Inputs inputs, CurveRange& out) noexcept {
    for (usize index = 0; index < 4; ++index) {
        out.curve.points[index] = inputs[index + 1].Get<Vec3d>();
        if (!out.curve.points[index].IsFinite()) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }
    }

    if (!ReadFinite(context, inputs[5], out.from) || !ReadFinite(context, inputs[6], out.to)) {
        return false;
    }

    out.from = math::Clamp(out.from, 0.0, 1.0);
    out.to = math::Clamp(out.to, 0.0, 1.0);
    if (out.from > out.to) {
        // 거꾸로 가는 구간은 뒤집은 곡선의 바로 가는 구간이다.
        const RigBezier& curve = out.curve;
        out.curve = RigBezier{{curve.points[3], curve.points[2], curve.points[1], curve.points[0]}};
        out.from = 1.0 - out.from;
        out.to = 1.0 - out.to;
    }

    return true;
}

// 곡선 위를 직선 거리로 한 걸음씩 나아간다. Path는 RigBezierPath나 RigSplinePath다.
template <typename Path>
class CurveWalk {
public:
    // from과 to는 곡선의 ratio이고 from이 to보다 크지 않다.
    CurveWalk(const Path& path, double from, double to) noexcept
        : path_(path), place_(path.At(from)), ratio_(from), end_(to) {
    }

    const Vec3d& Place() const noexcept {
        return place_;
    }

    double Ratio() const noexcept {
        return ratio_;
    }

    // 지금 자리에서 직선 거리가 length인 앞쪽의 가장 가까운 자리로 간다. 곡선이 모자라면 구간의
    // 끝에서 접선으로 이어 간다.
    void Step(double length) noexcept {
        const double samples = path_.Samples();
        double low = ratio_;
        for (double sample = platform::PlatformMath::Floor(low * samples) + 1.0; low < end_;
             ++sample) {
            const double high = math::Min(sample / samples, end_);
            if (Distance(path_.At(high), place_) >= length) {
                MoveBetween(low, high, length);
                return;
            }

            low = high;
        }

        // 끝에서 접선으로 s만큼 간 자리와 지금 자리 사이가 length인 s다. 지금 자리는 끝에서
        // length보다 멀지 않다.
        const Vec3d end = path_.At(end_);
        const Vec3d direction = path_.DirectionAt(end_);
        const Vec3d offset = end - place_;
        const double along = Dot(offset, direction);
        const double root =
            math::Sqrt(math::Max(along * along + length * length - offset.LengthSquared(), 0.0));
        ratio_ = end_;
        place_ = end + direction * (root - along);
    }

private:
    // low에서는 length보다 가깝고 high에서는 가깝지 않다.
    void MoveBetween(double low, double high, double length) noexcept {
        constexpr int32 HalvingCount = 40;
        const Vec3d start = place_;
        for (int32 halving = 0; halving < HalvingCount; ++halving) {
            const double middle = (low + high) * 0.5;
            if (Distance(path_.At(middle), start) >= length) {
                high = middle;
            } else {
                low = middle;
            }
        }

        ratio_ = high;
        place_ = path_.At(high);
    }

    const Path& path_;
    Vec3d place_;
    double ratio_ = 0.0;
    double end_ = 1.0;
};

// 사슬을 곡선에 놓는 노드의 임시 배열이다.
struct FitChain {
    RigChain chain;
    RigChainPath path;
    // 요소가 놓인 자리의 곡선의 ratio다.
    Span<double> ratios;
};

// 요소를 놓을 자리와, 그 자리의 곡선의 ratio를 구한다. minimum과 maximum은 길이의 비율이고
// minimum이 더 크지 않다.
template <typename Path>
void PlaceOnCurve(const Path& path, double minimum, double maximum, RigChainAlignment alignment,
                  FitChain& fit) noexcept {
    const Span<Transform3d> places = fit.chain.after;
    const double from = minimum * path.Length();
    const double to = maximum * path.Length();
    if (alignment == RigChainAlignment::Stretched) {
        for (usize index = 0; index < places.Size(); ++index) {
            const double part = fit.path.RatioOf(index);
            fit.ratios[index] = path.RatioAt(part >= 1.0 ? to : from + (to - from) * part);
            places[index].translation = path.At(fit.ratios[index]);
        }

        return;
    }

    CurveWalk<Path> walk(path, path.RatioAt(from), path.RatioAt(to));
    for (usize index = 0; index < places.Size(); ++index) {
        if (index != 0) {
            walk.Step(fit.path.distances[index] - fit.path.distances[index - 1]);
        }

        fit.ratios[index] = walk.Ratio();
        places[index].translation = walk.Place();
    }
}

// 곡선에 놓은 요소마다 첫째 축으로 다음 요소를 본다.
template <typename Path>
void AimAlongCurve(const Path& path, const RigAimAxes& axes, const RigAimGoal& pole,
                   FitChain& fit) noexcept {
    const Span<Transform3d> places = fit.chain.after;
    for (usize index = 0; index < places.Size(); ++index) {
        const usize start = index + 1 < places.Size() ? index : index - 1;
        RigAimGoal forward{places[start + 1].translation - places[start].translation,
                           RigTargetKind::Direction};
        if (forward.value.Length() <= NearlyZeroLength) {
            forward.value = path.DirectionAt(fit.ratios[index]);
        }

        places[index].rotation = AimRotation(fit.chain.before[index].rotation,
                                             places[index].translation, axes, forward, pole);
    }
}

void ExecuteFit(RigExecutionContext& context, const void* settings, Inputs inputs,
                Outputs) noexcept {
    const auto& chosen = *static_cast<const RigFitChainProperties*>(settings);
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    const int32 samples =
        math::Clamp(inputs[7].Get<int32>(), RigBezierPath::MinSamples, RigBezierPath::MaxSamples);
    double weight = 0.0;
    CurveRange range;
    RigAimAxes axes;
    RigAimGoal pole;
    uint32 next = 10;
    if (!ReadWeight(context, inputs.Last(1), weight) || !HasEnoughItems(context, items, 2) ||
        !ReadCurve(context, inputs, range) || !ReadAimAxes(context, inputs[8], inputs[9], axes) ||
        !ReadGoalPins(context, inputs, next, chosen.poleKind, chosen.isPoleInSpace, pole) ||
        !context.Spend(count * 8 + static_cast<uint64>(samples))) {
        return;
    }

    FitChain fit;
    if (!SplitScratch(
            context, RigScratchPart{fit.chain.elements, count},
            RigScratchPart{fit.chain.before, count}, RigScratchPart{fit.chain.after, count},
            RigScratchPart{fit.chain.blended, count}, RigScratchPart{fit.path.distances, count},
            RigScratchPart{fit.ratios, count}) ||
        !FindChain(context, items, fit.chain.elements)) {
        return;
    }

    const RigBezierPath path(range.curve, samples);
    if (!(path.Length() > NearlyZeroLength)) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    fit.chain.Load(context.Hierarchy());
    fit.path.Measure(fit.chain.before);
    PlaceOnCurve(path, range.from, range.to, chosen.alignment, fit);
    AimAlongCurve(path, axes, pole, fit);
    fit.chain.Write(context, weight, ReadChildMotion(inputs.Last()));
}

void ExecuteFitOnSpline(RigExecutionContext& context, const void* settings, Inputs inputs,
                        Outputs) noexcept {
    const auto& chosen = *static_cast<const RigFitChainProperties*>(settings);
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    double weight = 0.0;
    RigSplineRange range;
    RigSplinePath path;
    RigAimAxes axes;
    RigAimGoal pole;
    uint32 next = 7;
    if (!ReadWeight(context, inputs.Last(1), weight) || !HasEnoughItems(context, items, 2) ||
        !ReadSamples(context, inputs[1], path.samples) ||
        !range.Read(context, inputs[2], inputs[3]) ||
        !ReadAimAxes(context, inputs[4], inputs[5], axes) ||
        !ReadGoalPins(context, inputs, next, chosen.poleKind, chosen.isPoleInSpace, pole) ||
        !context.Spend(count * 8)) {
        return;
    }

    FitChain fit;
    Span<Transform3d> reversed;
    if (!SplitScratch(
            context, RigScratchPart{fit.chain.elements, count},
            RigScratchPart{fit.chain.before, count}, RigScratchPart{fit.chain.after, count},
            RigScratchPart{fit.chain.blended, count}, RigScratchPart{fit.path.distances, count},
            RigScratchPart{fit.ratios, count}, RigScratchPart{path.distances, path.samples.Size()},
            RigScratchPart{reversed, range.isReversed ? path.samples.Size() : 0}) ||
        !FindChain(context, items, fit.chain.elements) ||
        !path.MeasureForChain(context, reversed)) {
        return;
    }

    fit.chain.Load(context.Hierarchy());
    if (inputs[6].Get<bool>()) {
        fit.path.MeasureRest(context.Hierarchy(), fit.chain.elements);
    } else {
        fit.path.Measure(fit.chain.before);
    }

    PlaceOnCurve(path, range.minimum, range.maximum, chosen.alignment, fit);
    AimAlongCurve(path, axes, pole, fit);
    fit.chain.Write(context, weight, ReadChildMotion(inputs.Last()));
}

constexpr RigNodeType Nodes[] = {
    WithSettings<RigFitChainProperties, &ReadSettings>(WithProperties(
        ExecutionNode("Rig.FitChainOnCurve", "Fit Chain On Curve", "Hierarchy|Chain", FitPins,
                      &ExecuteFit, "Bezier Spline Spine Tail Tentacle",
                      "Places a chain on a curve through four points. Stretched changes the "
                      "distances between the items so that the chain covers the curve. Front keeps "
                      "the distances and goes on in a straight line where the curve ends. The "
                      "primary axis points at the next item. A secondary axis of zero adds no "
                      "roll."),
        &GeneratedType<RigFitChainProperties>::Schema, &DescribeFit)),
    WithSettings<RigFitChainProperties, &ReadSettings>(WithProperties(
        ExecutionNode("Rig.FitChainOnSpline", "Fit Chain On Spline", "Hierarchy|Chain",
                      SplineFitPins, &ExecuteFitOnSpline, "Curve Spine Tail Tentacle Rope",
                      "Places a chain on a spline. Stretched changes the distances between the "
                      "items so that the chain covers the spline. Front keeps the distances and "
                      "goes on in a straight line where the spline ends. The primary axis points "
                      "at the next item. A secondary axis of zero adds no roll. Initial Lengths "
                      "takes the distances from the initial pose, so that items that keep their "
                      "place between frames do not drift."),
        &GeneratedType<RigFitChainProperties>::Schema, &DescribeFit)),
};

} // namespace

} // namespace curve_chain_rig_nodes_file

Span<const RigNodeType> CurveChainNodes() noexcept {
    return curve_chain_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
