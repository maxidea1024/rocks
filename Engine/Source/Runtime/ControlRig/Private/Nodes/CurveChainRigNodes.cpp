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

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigFitChainProperties.generated.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>

// 사슬을 곡선에 놓는 노드다(Docs/Design/ControlRig 14.1절).
namespace rocks::rig_nodes {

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

// 곡선 위를 직선 거리로 한 걸음씩 나아간다.
class CurveWalk {
public:
    // from과 to는 곡선의 ratio이고 from이 to보다 크지 않다.
    CurveWalk(const RigBezierPath& path, double from, double to) noexcept
        : path_(path), place_(path.Curve().At(from)), ratio_(from), end_(to) {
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
        const RigBezier& curve = path_.Curve();
        const double samples = path_.Samples();
        double low = ratio_;
        for (double sample = platform::PlatformMath::Floor(low * samples) + 1.0; low < end_;
             ++sample) {
            const double high = math::Min(sample / samples, end_);
            if (Distance(curve.At(high), place_) >= length) {
                MoveBetween(low, high, length);
                return;
            }

            low = high;
        }

        // 끝에서 접선으로 s만큼 간 자리와 지금 자리 사이가 length인 s다. 지금 자리는 끝에서
        // length보다 멀지 않다.
        const Vec3d end = curve.At(end_);
        const Vec3d direction = curve.DirectionAt(end_);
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
            if (Distance(path_.Curve().At(middle), start) >= length) {
                high = middle;
            } else {
                low = middle;
            }
        }

        ratio_ = high;
        place_ = path_.Curve().At(high);
    }

    const RigBezierPath& path_;
    Vec3d place_;
    double ratio_ = 0.0;
    double end_ = 1.0;
};

// 요소를 놓을 자리와, 그 자리의 곡선의 ratio를 구한다.
void PlaceOnCurve(const RigBezierPath& path, const CurveRange& range, RigChainAlignment alignment,
                  const RigChainPath& chainPath, Span<Transform3d> places,
                  Span<double> ratios) noexcept {
    const double from = range.from * path.Length();
    const double to = range.to * path.Length();
    if (alignment == RigChainAlignment::Stretched) {
        for (usize index = 0; index < places.Size(); ++index) {
            const double part = chainPath.RatioOf(index);
            ratios[index] = path.RatioAt(part >= 1.0 ? to : from + (to - from) * part);
            places[index].translation = path.Curve().At(ratios[index]);
        }

        return;
    }

    CurveWalk walk(path, path.RatioAt(from), path.RatioAt(to));
    for (usize index = 0; index < places.Size(); ++index) {
        if (index != 0) {
            walk.Step(chainPath.distances[index] - chainPath.distances[index - 1]);
        }

        ratios[index] = walk.Ratio();
        places[index].translation = walk.Place();
    }
}

// 축과 극을 읽는다. 둘째 축이 0이면 굴리지 않는다. 거짓이면 오류를 알렸다. next는 Pole 핀이다.
bool ReadFitAxes(RigNodeContext& context, const RigFitChainProperties& chosen, Inputs inputs,
                 uint32 next, RigAimAxes& axes, RigAimGoal& pole) noexcept {
    if (!ReadAimAxis(context, inputs[next - 2], axes.primary) ||
        !ReadGoalPins(context, inputs, next, chosen.poleKind, chosen.isPoleInSpace, pole)) {
        return false;
    }

    const RigValueView& secondary = inputs[9];
    if (secondary.Get<Vec3d>() == Vec3d()) {
        axes.secondaryWeight = 0.0;
        return true;
    }

    return ReadAimAxis(context, secondary, axes.secondary);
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
    if (!ReadWeight(context, inputs[inputs.Size() - 2], weight) ||
        !HasEnoughItems(context, items, 2) || !ReadCurve(context, inputs, range) ||
        !ReadFitAxes(context, chosen, inputs, 10, axes, pole) ||
        !context.Spend(count * 8 + static_cast<uint64>(samples))) {
        return;
    }

    RigChain chain;
    RigChainPath chainPath;
    Span<double> ratios;
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count},
                      RigScratchPart{chainPath.distances, count}, RigScratchPart{ratios, count}) ||
        !FindChain(context, items, chain.elements)) {
        return;
    }

    const RigBezierPath path(range.curve, samples);
    if (!(path.Length() > NearlyZeroLength)) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    chain.Load(context.Hierarchy());
    chainPath.Measure(chain.before);
    PlaceOnCurve(path, range, chosen.alignment, chainPath, chain.after, ratios);
    for (usize index = 0; index < count; ++index) {
        const usize start = index + 1 < count ? index : index - 1;
        RigAimGoal forward{chain.after[start + 1].translation - chain.after[start].translation,
                           RigTargetKind::Direction};
        if (forward.value.Length() <= NearlyZeroLength) {
            forward.value = path.Curve().DirectionAt(ratios[index]);
        }

        chain.after[index].rotation = AimRotation(
            chain.before[index].rotation, chain.after[index].translation, axes, forward, pole);
    }

    chain.Write(context, weight, ReadChildMotion(inputs[inputs.Size() - 1]));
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
};

} // namespace

Span<const RigNodeType> CurveChainNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
