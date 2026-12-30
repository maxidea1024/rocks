#include "RigConstraintParents.h"

#include "RigElementAccess.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::rig_nodes {

namespace {

// 몫이 이보다 작은 부모는 없는 것으로 본다.
constexpr double SmallestShare = 1.0e-4;

// 크기가 0인 부모에 붙은 자식은 한 점으로 모인다. 그 축은 크기가 1인 것으로 본다.
Transform3d WithoutFlatAxes(Transform3d value) noexcept {
    value.scale.x = IsZeroRigScale(value.scale.x) ? 1.0 : value.scale.x;
    value.scale.y = IsZeroRigScale(value.scale.y) ? 1.0 : value.scale.y;
    value.scale.z = IsZeroRigScale(value.scale.z) ? 1.0 : value.scale.z;
    return value;
}

double SafeAxis(double scale) noexcept {
    if (math::Abs(scale) >= NearlyZeroLength) {
        return scale;
    }

    return scale < 0.0 ? -NearlyZeroLength : NearlyZeroLength;
}

} // namespace

Span<const RigConstraintParent> ReadConstraintParents(RigNodeContext& context, uint32 child,
                                                      const RigValueView& parents,
                                                      const RigValueView& weights) noexcept {
    const Span<const RigConstraintParent> none;
    const Span<const RigElementRef> items = parents.Values<RigElementRef>();
    const Span<const double> given = weights.Values<double>();
    if (!given.IsEmpty() && given.Size() != items.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return none;
    }

    if (items.IsEmpty() || !context.Spend(items.Size())) {
        return none;
    }

    const Span<RigConstraintParent> found = context.Scratch<RigConstraintParent>(items.Size());
    if (found.Size() != items.Size()) {
        return none;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    usize count = 0;
    double largest = 0.0;
    for (usize index = 0; index < items.Size(); ++index) {
        const uint32 element = FindPlacedElement(context, items[index]);
        if (element == RigHierarchy::NoElement) {
            continue;
        }

        const double weight = given.IsEmpty() ? 1.0 : given[index];
        if (!math::IsFinite(weight)) {
            context.Fail(RigNodeError::NotFinite, items[index].key);
            continue;
        }

        if (weight <= 0.0) {
            continue;
        }

        // 결과를 다시 읽는 부모다. 프레임마다 쌓인다.
        if (child != RigHierarchy::NoElement && hierarchy.DependsOn(element, child)) {
            context.Fail(RigNodeError::ParentCycle, items[index].key);
            continue;
        }

        found[count++] = RigConstraintParent{element, weight};
        largest = math::Max(largest, weight);
    }

    // 가장 큰 것으로 먼저 나눠 합이 넘치지 않게 한다. 작은 몫을 뺀 뒤 다시 맞춘다.
    double total = 0.0;
    for (RigConstraintParent& parent : found.Slice(0, count)) {
        parent.weight /= largest;
        total += parent.weight;
    }

    usize kept = 0;
    double keptTotal = 0.0;
    for (usize index = 0; index < count; ++index) {
        if (found[index].weight / total >= SmallestShare) {
            keptTotal += found[index].weight;
            found[kept++] = found[index];
        }
    }

    for (RigConstraintParent& parent : found.Slice(0, kept)) {
        parent.weight /= keptTotal;
    }

    return found.Slice(0, kept);
}

void RigRotationBlend::Add(const Quatd& rotation, double weight) noexcept {
    weight_ += weight;
    if (mix_ == RigRotationMix::Shortest) {
        mixed_ = weight_ == weight ? rotation : MixedRotation(mixed_, rotation, weight / weight_);
        return;
    }

    // 부호만 다른 사원수는 같은 회전이다. 지금까지의 합과 같은 쪽으로 더한다.
    const double dot = mixed_.x * rotation.x + mixed_.y * rotation.y + mixed_.z * rotation.z +
                       mixed_.w * rotation.w;
    const double signedWeight = dot < 0.0 ? -weight : weight;
    mixed_ = Quatd(mixed_.x + rotation.x * signedWeight, mixed_.y + rotation.y * signedWeight,
                   mixed_.z + rotation.z * signedWeight, mixed_.w + rotation.w * signedWeight);
}

Quatd RigRotationBlend::Mixed() const noexcept {
    return NormalizedRigRotation(mixed_);
}

void RigScaleBlend::Add(const Vec3d& scale, double weight) noexcept {
    if (isEmpty_) {
        signs_ = RigScaleSigns(scale);
        isEmpty_ = false;
    }

    const Vec3d size(math::Abs(scale.x), math::Abs(scale.y), math::Abs(scale.z));
    if (!isProduct_) {
        mixed_ += size * weight;
        return;
    }

    mixed_.x *= platform::PlatformMath::Pow(math::Max(size.x, NearlyZeroLength), weight);
    mixed_.y *= platform::PlatformMath::Pow(math::Max(size.y, NearlyZeroLength), weight);
    mixed_.z *= platform::PlatformMath::Pow(math::Max(size.z, NearlyZeroLength), weight);
}

Vec3d SafeScale(const Vec3d& scale) noexcept {
    return Vec3d(SafeAxis(scale.x), SafeAxis(scale.y), SafeAxis(scale.z));
}

Transform3d MixParents(const RigHierarchy& hierarchy, Span<const RigConstraintParent> parents,
                       const Transform3d& start, bool keepsOffset, RigRotationMix mix) noexcept {
    Vec3d translation;
    RigRotationBlend rotation(mix);
    RigScaleBlend scale(false);
    for (const RigConstraintParent& parent : parents) {
        Transform3d placed = hierarchy.Transform(parent.element, RigSpace::Global);
        if (keepsOffset) {
            const Transform3d first = WithoutFlatAxes(
                hierarchy.Transform(parent.element, RigSpace::Global, RigPoseKind::Initial));
            placed = PlacedIn(RelativeTo(start, first), WithoutFlatAxes(placed));
        }

        translation += placed.translation * parent.weight;
        rotation.Add(placed.rotation, parent.weight);
        scale.Add(placed.scale, parent.weight);
    }

    return Transform3d(rotation.Mixed(), translation, scale.Mixed());
}

} // namespace rocks::rig_nodes
