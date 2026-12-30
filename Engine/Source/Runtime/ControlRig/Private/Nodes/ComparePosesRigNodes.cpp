#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementList.h"
#include "RigNodeTable.h"
#include "RigScratch.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigElementFilter.generated.h>
#include <ControlRig/RigPoseItem.h>
#include <ControlRig/RigSpace.generated.h>
#include <Core/Math/MathUtility.h>

// 두 pose에서 달라진 요소를 찾는 노드다(Docs/Design/ControlRig 9.10절).
namespace rocks::rig_nodes {

namespace compare_poses_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ComparePins[] = {
    RigArrayPin(RigInputPin("A", Type::PoseItem)),
    RigArrayPin(RigInputPin("B", Type::PoseItem)),
    Labeled(RigInputPin("AllItems", Type::Bool, true), "All Items"),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigEnumPin("Kind", RigElementFilter::All),
    RigEnumPin("Space", RigSpace::Local),
    Labeled(RigInputPin("PositionThreshold", Type::Float, 0.1), "Position Threshold"),
    Labeled(RigInputPin("RotationThreshold", Type::Float), "Rotation Threshold (deg)"),
    Labeled(RigInputPin("ScaleThreshold", Type::Float), "Scale Threshold"),
    Labeled(RigInputPin("CurveThreshold", Type::Float), "Curve Threshold"),
    RigOutputPin("Equal", Type::Bool),
    RigArrayPin(RigOutputPin("Changed", Type::Element)),
};

constexpr uint32 FirstThreshold = 6;

// 이보다 작은 문턱은 그것을 견주지 않는다는 뜻이다.
constexpr double SmallestThreshold = 1.0e-8;

// 달라졌다고 볼 차이다. 0이면 견주지 않는다.
struct Thresholds {
    double position = 0.0;
    double rotation = 0.0;
    double scale = 0.0;
    double curve = 0.0;
};

// 문턱 넷을 읽는다. 유한하지 않은 것이 있으면 NotFinite를 알리고 거짓이다.
bool ReadThresholds(RigNodeContext& context, Inputs inputs, Thresholds& out) noexcept {
    double* const targets[] = {&out.position, &out.rotation, &out.scale, &out.curve};
    for (uint32 index = 0; index < 4; ++index) {
        const double value = math::Abs(inputs[FirstThreshold + index].Get<double>());
        if (!math::IsFinite(value)) {
            context.Fail(RigNodeError::NotFinite);
            return false;
        }

        *targets[index] = value > SmallestThreshold ? value : 0.0;
    }

    return true;
}

// 견줄 수 없는 값(NaN)은 달라진 것이다.
bool IsWithin(double difference, double threshold) noexcept {
    return threshold == 0.0 || math::Abs(difference) < threshold;
}

bool IsWithin(const Vec3d& a, const Vec3d& b, double threshold) noexcept {
    return IsWithin(a.x - b.x, threshold) && IsWithin(a.y - b.y, threshold) &&
           IsWithin(a.z - b.z, threshold);
}

bool IsSame(const RigPoseItem& a, const RigPoseItem& b, bool usesLocal,
            const Thresholds& thresholds) noexcept {
    if (!HasRigTransform(a.element.key.kind)) {
        // 값이 없는 커브는 0이다. 섞을 때와 같다.
        return IsWithin(a.curveValue - b.curveValue, thresholds.curve);
    }

    const Transform3d& from = usesLocal ? a.local : a.global;
    const Transform3d& to = usesLocal ? b.local : b.global;
    return IsWithin(from.translation, to.translation, thresholds.position) &&
           IsWithin(from.scale, to.scale, thresholds.scale) &&
           (thresholds.rotation == 0.0 ||
            IsWithin(math::RadiansToDegrees(AngularDistance(from.rotation, to.rotation)),
                     thresholds.rotation));
}

// 요소 하나를 견줄 자리다.
struct PoseMatch {
    // 두 pose에서의 번호다. 없으면 NoElement다.
    uint32 a = NoElement;
    uint32 b = NoElement;
    // 견줄 것이고 아직 견주지 않았는지다.
    bool isPending = false;
};

// 견준 결과를 모은다. 요소는 한 번만 견준다.
class PoseComparison {
public:
    PoseComparison(RigNodeContext& context, Inputs inputs, const Thresholds& thresholds,
                   Span<PoseMatch> matches, Span<uint32> changed) noexcept
        : hierarchy_(context.Hierarchy()), a_(inputs[0].Values<RigPoseItem>()),
          b_(inputs[1].Values<RigPoseItem>()), filter_(ReadFilter(inputs[4])),
          space_(ReadSpace(inputs[5])), thresholds_(thresholds), matches_(matches),
          changed_(changed) {
    }

    void Compare(uint32 element) noexcept {
        if (element == NoElement || !matches_[element].isPending) {
            return;
        }

        PoseMatch& match = matches_[element];
        match.isPending = false;
        if (!PassesFilter(hierarchy_.Kind(element), filter_)) {
            return;
        }

        const bool usesLocal = space_ == RigSpace::Local || hierarchy_.IsChannel(element);
        if (match.a == NoElement || match.b == NoElement ||
            !IsSame(a_[match.a], b_[match.b], usesLocal, thresholds_)) {
            changed_[count_++] = element;
        }
    }

    Span<const uint32> Changed() const noexcept {
        return changed_.Left(count_);
    }

private:
    const RigHierarchy& hierarchy_;
    Span<const RigPoseItem> a_;
    Span<const RigPoseItem> b_;
    RigElementFilter filter_;
    RigSpace space_;
    const Thresholds& thresholds_;
    Span<PoseMatch> matches_;
    Span<uint32> changed_;
    uint32 count_ = 0;
};

// A, B, All Items, Items, Kind, Space와 문턱 넷의 순서다.
void EvaluateCompare(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    const Span<const RigPoseItem> a = inputs[0].Values<RigPoseItem>();
    const Span<const RigPoseItem> b = inputs[1].Values<RigPoseItem>();
    const bool isAll = inputs[2].Get<bool>();
    const Span<const RigElementRef> items =
        isAll ? Span<const RigElementRef>() : inputs[3].Values<RigElementRef>();
    const uint32 elementCount = context.Hierarchy().ElementCount();
    Thresholds thresholds;
    Span<PoseMatch> matches;
    Span<uint32> changed;
    if (!ReadThresholds(context, inputs, thresholds) ||
        !context.Spend(static_cast<uint64>(a.Size()) + b.Size() + items.Size() + elementCount) ||
        !SplitScratch(context, RigScratchPart{matches, elementCount},
                      RigScratchPart{changed, elementCount})) {
        return;
    }

    for (PoseMatch& match : matches) {
        match = PoseMatch();
    }

    // 같은 요소가 여럿이면 뒤의 것이 이긴다. rig에 없는 요소는 견주지 않는다.
    for (uint32 index = 0; index < a.Size(); ++index) {
        const uint32 element = context.TryFindElement(a[index].element);
        if (element != NoElement) {
            matches[element].a = index;
            matches[element].isPending = isAll;
        }
    }

    for (uint32 index = 0; index < b.Size(); ++index) {
        const uint32 element = context.TryFindElement(b[index].element);
        if (element != NoElement) {
            matches[element].b = index;
            matches[element].isPending = isAll;
        }
    }

    PoseComparison comparison(context, inputs, thresholds, matches, changed);
    for (const RigElementRef& item : items) {
        const uint32 element = context.FindElement(item);
        if (element != NoElement) {
            matches[element].isPending = true;
        }
    }

    // 고른 것이면 고른 차례, 아니면 A의 차례 뒤에 B에만 있는 것이다.
    for (const RigElementRef& item : items) {
        comparison.Compare(context.TryFindElement(item));
    }

    for (const Span<const RigPoseItem> pose : {a, b}) {
        for (const RigPoseItem& item : pose) {
            comparison.Compare(isAll ? context.TryFindElement(item.element) : NoElement);
        }
    }

    const Span<const uint32> found = comparison.Changed();
    outputs[0].Get<bool>() = found.IsEmpty();
    if (context.Resize(outputs[1], static_cast<uint32>(found.Size()))) {
        const Span<RigElementRef> results = outputs[1].Values<RigElementRef>();
        for (uint32 index = 0; index < found.Size(); ++index) {
            results[index] = context.Hierarchy().Reference(found[index]);
        }
    }
}

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.ComparePoses", "Compare Poses", "Hierarchy|Pose", ComparePins, &EvaluateCompare,
             "Delta Difference Changed Equal Cache Get",
             "Finds the items that are different in two poses. An item that only one of the poses "
             "has is different. A difference as large as its threshold counts, and a threshold of "
             "0 ignores that part. Turn off All Items to compare only the listed items."),
};

} // namespace

} // namespace compare_poses_rig_nodes_file

Span<const RigNodeType> ComparePosesNodes() noexcept {
    return compare_poses_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
