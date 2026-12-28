#include "RigControlTransform.h"

#include <ControlRig/RigHierarchy.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 변환을 읽고 쓰는 일과, 부모들을 섞는 계산이다(Docs/Design/ControlRig 2.2, 2.3절).
namespace rocks {

namespace {

Quatd NormalizedRigRotation(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

// 요소가 따르는 부모들의 가중을 성분마다 더한 것이다.
struct RigWeightSum {
    uint32 translationCount = 0;
    uint32 rotationCount = 0;
    uint32 scaleCount = 0;
    // 따르는 부모의 수다. 하나이고 세 성분을 모두 따르면 섞지 않는다.
    uint32 linkCount = 0;
    RigParentWeight total = RigParentWeight(0.0);

    void Add(const RigParentWeight& weight) noexcept {
        linkCount += weight.AffectsAny() ? 1 : 0;
        if (RigParentWeight::Affects(weight.translation)) {
            ++translationCount;
            total.translation += weight.translation;
        }

        if (RigParentWeight::Affects(weight.rotation)) {
            ++rotationCount;
            total.rotation += weight.rotation;
        }

        if (RigParentWeight::Affects(weight.scale)) {
            ++scaleCount;
            total.scale += weight.scale;
        }
    }

    bool IsSingleParent() const noexcept {
        return linkCount == 1 && translationCount == 1 && rotationCount == 1 && scaleCount == 1;
    }
};

// 회전을 가중으로 섞는다. 둘이면 구면 보간, 셋부터는 첫 회전과 같은 쪽으로 부호를 맞춘 평균이다(UE
// IntegrateParentConstraintQuat).
class RigRotationBlend {
public:
    explicit RigRotationBlend(uint32 count) noexcept : isPair_(count == 2) {
    }

    // 정규화한 가중의 합은 1이다.
    void Add(const Quatd& rotation, double weight) noexcept {
        if (count_ == 0) {
            first_ = rotation;
        } else if (isPair_) {
            pair_ = Slerp(first_, rotation, weight);
        }

        const double sign = count_ != 0 && Dot(rotation, first_) <= 0.0 ? -weight : weight;
        sum_ = Quatd(sum_.x + rotation.x * sign, sum_.y + rotation.y * sign,
                     sum_.z + rotation.z * sign, sum_.w + rotation.w * sign);
        ++count_;
    }

    Quatd Result() const noexcept {
        if (count_ <= 1) {
            return first_;
        }

        if (isPair_) {
            return pair_;
        }

        // 서로 지우는 회전들이면 첫 회전을 쓴다.
        const auto unit = sum_.TryNormalize();
        return unit ? unit.Value() : first_;
    }

private:
    Quatd first_;
    Quatd pair_;
    Quatd sum_ = Quatd(0.0, 0.0, 0.0, 0.0);
    uint32 count_ = 0;
    bool isPair_ = false;
};

bool IsZeroRigScale(double scale) noexcept {
    return math::Abs(scale) <= math::SmallNumber<double>;
}

// scale이 0인 축은 되구할 수 없으므로 previous의 것을 쓴다(UE CompensateZeroScale).
Vec3d KeepZeroScaleAxes(const Vec3d& value, const Vec3d& scale, const Vec3d& previous) noexcept {
    return Vec3d(IsZeroRigScale(scale.x) ? previous.x : value.x,
                 IsZeroRigScale(scale.y) ? previous.y : value.y,
                 IsZeroRigScale(scale.z) ? previous.z : value.z);
}

double SafeRigDivide(double value, double divisor) noexcept {
    return IsZeroRigScale(divisor) ? 0.0 : value / divisor;
}

bool HasValidRigTransform(const Transform3d& value) noexcept {
    return value.translation.IsFinite() && value.scale.IsFinite() &&
           value.rotation.TryNormalize().IsOk();
}

} // namespace

Transform3d RigHierarchy::OffsetLocal(uint32 element, uint32 pose) const noexcept {
    const Element& entry = elements_[element];
    const Transform3d& local = entry.poses[pose].local;
    return entry.key.kind == RigElementKind::Control
               ? Transform3d::MultiplyDiscardShear(local, controls_[entry.detail].offsets[pose])
               : local;
}

Transform3d RigHierarchy::ApplyParents(uint32 element, uint32 pose,
                                       const Transform3d& base) const noexcept {
    RigWeightSum sum;
    const uint32 firstLink = elements_[element].firstParent;
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        sum.Add(links_[link].weights[pose]);
    }

    Transform3d result = base;
    Vec3d translation = Vec3d::Zero();
    Vec3d scale = Vec3d::Zero();
    RigRotationBlend rotation(sum.rotationCount);
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        const RigParentWeight& weight = links_[link].weights[pose];
        if (!weight.AffectsAny()) {
            continue;
        }

        Transform3d placed = Transform3d::MultiplyDiscardShear(
            base, elements_[links_[link].parent].poses[pose].global);
        placed.rotation = NormalizedRigRotation(placed.rotation);
        if (sum.IsSingleParent()) {
            return placed;
        }

        if (RigParentWeight::Affects(weight.translation)) {
            translation =
                translation + placed.translation * (weight.translation / sum.total.translation);
        }

        if (RigParentWeight::Affects(weight.rotation)) {
            rotation.Add(placed.rotation, weight.rotation / sum.total.rotation);
        }

        if (RigParentWeight::Affects(weight.scale)) {
            scale = scale + placed.scale * (weight.scale / sum.total.scale);
        }
    }

    if (sum.translationCount != 0) {
        result.translation = translation;
    }

    if (sum.rotationCount != 0) {
        result.rotation = rotation.Result();
    }

    if (sum.scaleCount != 0) {
        result.scale = scale;
    }

    result.rotation = NormalizedRigRotation(result.rotation);
    return result;
}

Transform3d RigHierarchy::RemoveParents(uint32 element, uint32 pose, const Transform3d& global,
                                        const Transform3d& previous) const noexcept {
    RigWeightSum sum;
    const uint32 firstLink = elements_[element].firstParent;
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        sum.Add(links_[link].weights[pose]);
    }

    // 이동은 base의 이동에 대해 선형이다: Σ 가중 × (부모의 회전 × (부모의 크기 × 이동) + 부모의
    // 이동). 축마다의 합이 columns이고 상수의 합이 origin이다. 회전과 크기는 곱이라 섞은 부모로
    // 나누면 된다.
    Vec3d columns[3];
    Vec3d origin = Vec3d::Zero();
    Vec3d reach = Vec3d::Zero();
    Vec3d scale = Vec3d::Zero();
    RigRotationBlend rotation(sum.rotationCount);
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        const RigParentWeight& weight = links_[link].weights[pose];
        if (!weight.AffectsAny()) {
            continue;
        }

        const Transform3d& parent = elements_[links_[link].parent].poses[pose].global;
        if (sum.IsSingleParent()) {
            Transform3d base = global.RelativeToDiscardShear(parent);
            base.rotation = NormalizedRigRotation(base.rotation);
            base.translation =
                KeepZeroScaleAxes(base.translation, parent.scale, previous.translation);
            base.scale = KeepZeroScaleAxes(base.scale, parent.scale, previous.scale);
            return base;
        }

        if (RigParentWeight::Affects(weight.translation)) {
            const double share = weight.translation / sum.total.translation;
            columns[0] =
                columns[0] + parent.rotation.RotateVector(Vec3d(parent.scale.x, 0.0, 0.0)) * share;
            columns[1] =
                columns[1] + parent.rotation.RotateVector(Vec3d(0.0, parent.scale.y, 0.0)) * share;
            columns[2] =
                columns[2] + parent.rotation.RotateVector(Vec3d(0.0, 0.0, parent.scale.z)) * share;
            origin = origin + parent.translation * share;
            reach = reach + parent.scale.GetAbs() * share;
        }

        if (RigParentWeight::Affects(weight.rotation)) {
            rotation.Add(parent.rotation, weight.rotation / sum.total.rotation);
        }

        if (RigParentWeight::Affects(weight.scale)) {
            scale = scale + parent.scale * (weight.scale / sum.total.scale);
        }
    }

    Transform3d base = global;
    if (sum.translationCount != 0) {
        const Vec3d offset = global.translation - origin;
        const Vec3d normal = Cross(columns[1], columns[2]);
        const double determinant = Dot(columns[0], normal);
        // 마주 보는 부모를 섞으면 공간이 눌려 되구할 수 없다. 눌린 축에도 1e-16쯤의 길이가 남으므로
        // 섞은 축이 아니라 섞기 전의 길이와 견준다.
        const double size = reach.x * reach.y * reach.z;
        base.translation =
            math::Abs(determinant) > size * 1.0e-6 && size > 0.0
                ? Vec3d(Dot(offset, normal), Dot(offset, Cross(columns[2], columns[0])),
                        Dot(offset, Cross(columns[0], columns[1]))) /
                      determinant
                : previous.translation;
    }

    if (sum.rotationCount != 0) {
        base.rotation = rotation.Result().Conjugate() * global.rotation;
    }

    if (sum.scaleCount != 0) {
        base.scale = KeepZeroScaleAxes(Vec3d(SafeRigDivide(global.scale.x, scale.x),
                                             SafeRigDivide(global.scale.y, scale.y),
                                             SafeRigDivide(global.scale.z, scale.z)),
                                       scale, previous.scale);
    }

    base.rotation = NormalizedRigRotation(base.rotation);
    return base;
}

void RigHierarchy::UpdateGlobal(uint32 element, uint32 pose) const noexcept {
    if (elements_[element].poses[pose].isGlobalValid) {
        return;
    }

    // 부모부터 구한다. 순환이 없으므로 stack_은 요소의 수를 넘지 않는다.
    stack_.Clear();
    (void)stack_.TryPushBack(element);
    while (!stack_.IsEmpty()) {
        const uint32 current = stack_.Last();
        uint32 waiting = NoElement;
        for (uint32 link = elements_[current].firstParent; link != NoElement;
             link = links_[link].nextParent) {
            const uint32 parent = links_[link].parent;
            if (links_[link].weights[pose].AffectsAny() &&
                !elements_[parent].poses[pose].isGlobalValid) {
                waiting = parent;
                break;
            }
        }

        if (waiting != NoElement) {
            (void)stack_.TryPushBack(waiting);
            continue;
        }

        ElementPose& state = elements_[current].poses[pose];
        ROCKS_ASSERT(state.isLocalValid);
        state.global = ApplyParents(current, pose, OffsetLocal(current, pose));
        state.isGlobalValid = true;
        (void)stack_.TryPopBack();
    }
}

void RigHierarchy::UpdateParents(uint32 element, uint32 pose) const noexcept {
    for (uint32 link = elements_[element].firstParent; link != NoElement;
         link = links_[link].nextParent) {
        if (links_[link].weights[pose].AffectsAny()) {
            UpdateGlobal(links_[link].parent, pose);
        }
    }
}

Transform3d RigHierarchy::LocalFromGlobal(uint32 element, uint32 pose,
                                          const Transform3d& global) const noexcept {
    Transform3d local = RemoveParents(element, pose, global, OffsetLocal(element, pose));
    const Element& entry = elements_[element];
    if (entry.key.kind == RigElementKind::Control) {
        const Transform3d& offset = controls_[entry.detail].offsets[pose];
        const Transform3d& previous = entry.poses[pose].local;
        local = local.RelativeToDiscardShear(offset);
        local.rotation = NormalizedRigRotation(local.rotation);
        local.translation =
            KeepZeroScaleAxes(local.translation, offset.scale, previous.translation);
        local.scale = KeepZeroScaleAxes(local.scale, offset.scale, previous.scale);
    }

    return local;
}

void RigHierarchy::UpdateLocal(uint32 element, uint32 pose) const noexcept {
    if (!elements_[element].poses[pose].isLocalValid) {
        // global이 맞는 요소는 부모의 global도 맞는다.
        ComputeLocal(element, pose);
    }
}

Transform3d RigHierarchy::Transform(uint32 element, RigSpace space,
                                    RigPoseKind pose) const noexcept {
    ROCKS_ASSERT(HasRigTransform(Kind(element)));
    const uint32 index = IndexOf(pose);
    if (space == RigSpace::Local) {
        UpdateLocal(element, index);
        return elements_[element].poses[index].local;
    }

    UpdateGlobal(element, index);
    return elements_[element].poses[index].global;
}

bool RigHierarchy::SetTransform(uint32 element, const Transform3d& value, RigSpace space,
                                RigPoseKind pose, RigChildMotion children) noexcept {
    const RigElementKind kind = Kind(element);
    if (!HasRigTransform(kind) || !HasValidRigTransform(value)) {
        return false;
    }

    const uint32 index = IndexOf(pose);
    Transform3d normalized = value;
    normalized.rotation = NormalizedRigRotation(value.rotation);
    if (kind == RigElementKind::Control) {
        if (space == RigSpace::Global) {
            UpdateLocal(element, index);
            UpdateParents(element, index);
            normalized = LocalFromGlobal(element, index, normalized);
        }

        WriteControlLocal(element, index, normalized, children);
    } else if (space == RigSpace::Local) {
        WriteLocal(element, index, normalized, children);
    } else {
        WriteGlobal(element, index, normalized, children);
    }

    return true;
}

void RigHierarchy::InvalidateFollowers(uint32 element, uint32 pose) noexcept {
    // global이 낡은 요소를 따르는 것은 이미 모두 낡았다.
    if (!elements_[element].poses[pose].isGlobalValid) {
        return;
    }

    // 요소마다 맞음에서 낡음으로 바뀔 때 한 번만 넣으므로 stack_은 요소의 수를 넘지 않는다. local을
    // 되구할 때 읽는 부모의 global은 아직 옛 값이다. 낡았다고 표시했을 뿐 덮어쓰지 않았다.
    stack_.Clear();
    (void)stack_.TryPushBack(element);
    while (!stack_.IsEmpty()) {
        const uint32 current = stack_.Last();
        (void)stack_.TryPopBack();
        for (uint32 link = elements_[current].firstChild; link != NoElement;
             link = links_[link].nextChild) {
            const uint32 child = links_[link].child;
            ElementPose& state = elements_[child].poses[pose];
            if (!state.isGlobalValid || !links_[link].weights[pose].AffectsAny()) {
                continue;
            }

            if (!state.isLocalValid) {
                ComputeLocal(child, pose);
            }

            state.isGlobalValid = false;
            (void)stack_.TryPushBack(child);
        }
    }
}

void RigHierarchy::HoldChildren(uint32 element, uint32 pose) noexcept {
    for (uint32 link = elements_[element].firstChild; link != NoElement;
         link = links_[link].nextChild) {
        if (links_[link].weights[pose].AffectsAny()) {
            UpdateGlobal(links_[link].child, pose);
        }
    }

    for (uint32 link = elements_[element].firstChild; link != NoElement;
         link = links_[link].nextChild) {
        if (links_[link].weights[pose].AffectsAny()) {
            const uint32 child = links_[link].child;
            // 커브는 자식이 되지 못하고, local을 되구할 때 앞 local을 쓴다.
            UpdateLocal(child, pose);
            elements_[child].poses[pose].isLocalValid = false;
        }
    }
}

void RigHierarchy::WriteLocal(uint32 element, uint32 pose, const Transform3d& local,
                              RigChildMotion children) noexcept {
    ElementPose& state = elements_[element].poses[pose];
    if (state.isLocalValid && IsSameTransform(state.local, local)) {
        return;
    }

    if (children == RigChildMotion::Stay) {
        HoldChildren(element, pose);
    } else {
        InvalidateFollowers(element, pose);
    }

    state.local = local;
    state.isLocalValid = true;
    state.isGlobalValid = false;
    if (children == RigChildMotion::Stay) {
        // 자식의 global이 맞으므로 이 요소의 global도 맞아야 한다.
        UpdateGlobal(element, pose);
    }
}

void RigHierarchy::WriteGlobal(uint32 element, uint32 pose, const Transform3d& global,
                               RigChildMotion children) noexcept {
    ElementPose& state = elements_[element].poses[pose];
    if (state.isGlobalValid && IsSameTransform(state.global, global)) {
        return;
    }

    if (children == RigChildMotion::Stay) {
        HoldChildren(element, pose);
    } else {
        InvalidateFollowers(element, pose);
    }

    // global이 맞는 요소는 부모의 global도 맞아야 한다. 앞 local은 되구할 수 없는 축에 쓴다.
    UpdateLocal(element, pose);
    UpdateParents(element, pose);
    state.global = global;
    state.isGlobalValid = true;
    state.isLocalValid = false;
}

void RigHierarchy::InvalidateGlobals(uint32 pose) noexcept {
    for (Element& element : elements_) {
        element.poses[pose].isGlobalValid = false;
    }
}

void RigHierarchy::ResetToInitial() noexcept {
    constexpr uint32 Initial = IndexOf(RigPoseKind::Initial);
    constexpr uint32 Current = IndexOf(RigPoseKind::Current);
    for (Element& element : elements_) {
        element.poses[Current] = element.poses[Initial];
    }

    for (Link& link : links_) {
        link.weights[Current] = link.weights[Initial];
    }

    for (Control& control : controls_) {
        control.offsets[Current] = control.offsets[Initial];
        control.angles[Current] = control.angles[Initial];
    }

    for (Curve& curve : curves_) {
        curve = Curve{};
    }
}

void RigHierarchy::ResetToInitial(RigElementKind kind) noexcept {
    if (kind == RigElementKind::Curve) {
        for (Curve& curve : curves_) {
            curve = Curve{};
        }

        return;
    }

    constexpr uint32 Initial = IndexOf(RigPoseKind::Initial);
    constexpr uint32 Current = IndexOf(RigPoseKind::Current);
    // 모두 local을 구한 뒤에 바꾼다. 따르던 부모가 먼저 바뀌면 되구할 수 없다.
    for (uint32 element = 0; element < ElementCount(); ++element) {
        UpdateLocal(element, Current);
        if (Kind(element) == kind) {
            UpdateLocal(element, Initial);
        }
    }

    for (Element& element : elements_) {
        if (element.key.kind != kind) {
            continue;
        }

        element.poses[Current].local = element.poses[Initial].local;
        if (kind == RigElementKind::Control) {
            Control& control = controls_[element.detail];
            control.offsets[Current] = control.offsets[Initial];
            control.angles[Current] = control.angles[Initial];
        }

        for (uint32 link = element.firstParent; link != NoElement; link = links_[link].nextParent) {
            links_[link].weights[Current] = links_[link].weights[Initial];
        }
    }

    InvalidateGlobals(Current);
}

void RigHierarchy::StoreAsInitial() noexcept {
    constexpr uint32 Initial = IndexOf(RigPoseKind::Initial);
    constexpr uint32 Current = IndexOf(RigPoseKind::Current);
    for (Element& element : elements_) {
        element.poses[Initial] = element.poses[Current];
    }

    for (Link& link : links_) {
        link.weights[Initial] = link.weights[Current];
    }

    for (Control& control : controls_) {
        control.offsets[Initial] = control.offsets[Current];
        control.angles[Initial] = control.angles[Current];
    }
}

} // namespace rocks
