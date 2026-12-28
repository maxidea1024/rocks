#include "RigControlTransform.h"
#include "RigParentBlend.h"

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

    bool IsEmpty() const noexcept {
        return count_ == 0;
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

bool HasZeroRigScale(const Vec3d& scale) noexcept {
    return IsZeroRigScale(scale.x) || IsZeroRigScale(scale.y) || IsZeroRigScale(scale.z);
}

double RigSign(double value) noexcept {
    return value < 0.0 ? -1.0 : 1.0;
}

Vec3d RigScaleSigns(const Vec3d& scale) noexcept {
    return Vec3d(RigSign(scale.x), RigSign(scale.y), RigSign(scale.z));
}

// signs로 뒤집은 공간에서 본 회전이다. 두 번 하면 처음으로 돌아온다. 예: x만 뒤집으면 왼손의 회전이
// 오른손의 회전이 된다.
Quatd MirroredRigRotation(const Quatd& rotation, const Vec3d& signs) noexcept {
    return Quatd(rotation.x * signs.y * signs.z, rotation.y * signs.x * signs.z,
                 rotation.z * signs.x * signs.y, rotation.w);
}

// base를 parent에 붙인다. 엔진의 본과 같은 규칙이고, 크기가 0인 축이 있을 때만 다르다. 그때는
// 행렬에서 회전을 되찾을 수 없으므로 회전끼리 곱한다.
Transform3d PlaceRigTransform(const Transform3d& base, const Transform3d& parent) noexcept {
    Transform3d placed;
    if (HasZeroRigScale(base.scale) || HasZeroRigScale(parent.scale)) {
        placed.translation =
            parent.rotation.RotateVector(base.translation * parent.scale) + parent.translation;
        placed.rotation =
            parent.rotation * MirroredRigRotation(base.rotation, RigScaleSigns(parent.scale));
        placed.scale = base.scale * parent.scale;
    } else {
        placed = Transform3d::MultiplyDiscardShear(base, parent);
    }

    placed.rotation = NormalizedRigRotation(placed.rotation);
    return placed;
}

// PlaceRigTransform의 역이다. 크기가 0인 축은 previous의 것이다.
Transform3d RemoveRigTransform(const Transform3d& placed, const Transform3d& parent,
                               const Transform3d& previous) noexcept {
    Transform3d base;
    if (HasZeroRigScale(placed.scale) || HasZeroRigScale(parent.scale)) {
        const Quatd inverse = parent.rotation.Conjugate();
        const Vec3d offset = inverse.RotateVector(placed.translation - parent.translation);
        base.translation =
            Vec3d(SafeRigDivide(offset.x, parent.scale.x), SafeRigDivide(offset.y, parent.scale.y),
                  SafeRigDivide(offset.z, parent.scale.z));
        base.rotation = MirroredRigRotation(inverse * placed.rotation, RigScaleSigns(parent.scale));
        base.scale = Vec3d(SafeRigDivide(placed.scale.x, parent.scale.x),
                           SafeRigDivide(placed.scale.y, parent.scale.y),
                           SafeRigDivide(placed.scale.z, parent.scale.z));
        base.translation = KeepZeroScaleAxes(base.translation, parent.scale, previous.translation);
        base.scale = KeepZeroScaleAxes(base.scale, parent.scale, previous.scale);
    } else {
        base = placed.RelativeToDiscardShear(parent);
    }

    base.rotation = NormalizedRigRotation(base.rotation);
    return base;
}

double& RigAxis(Vec3d& vector, uint32 axis) noexcept {
    return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
}

// 대칭 행렬의 고유벡터를 Jacobi 회전으로 구한다. rows는 고윳값이 대각에 남고 vectors[i]가 i번째
// 고유벡터다.
void DiagonalizeRigMatrix(Vec3d (&rows)[3], Vec3d (&vectors)[3]) noexcept {
    vectors[0] = Vec3d(1.0, 0.0, 0.0);
    vectors[1] = Vec3d(0.0, 1.0, 0.0);
    vectors[2] = Vec3d(0.0, 0.0, 1.0);
    constexpr uint32 Sweeps = 12;
    for (uint32 step = 0; step < Sweeps * 3; ++step) {
        const uint32 first = step % 3 == 2 ? 1 : 0;
        const uint32 second = step % 3 == 0 ? 1 : 2;
        const double shared = RigAxis(rows[first], second);
        if (shared == 0.0) {
            continue;
        }

        const double angle = 0.5 * math::Atan2(2.0 * shared, RigAxis(rows[first], first) -
                                                                 RigAxis(rows[second], second));
        const double cosine = math::Cos(angle);
        const double sine = math::Sin(angle);
        for (Vec3d& row : rows) {
            const double left = RigAxis(row, first);
            const double right = RigAxis(row, second);
            RigAxis(row, first) = left * cosine + right * sine;
            RigAxis(row, second) = right * cosine - left * sine;
        }

        const auto rotate = [cosine, sine](Vec3d& left, Vec3d& right) noexcept {
            const Vec3d kept = left;
            left = kept * cosine + right * sine;
            right = right * cosine - kept * sine;
        };
        rotate(rows[first], rows[second]);
        rotate(vectors[first], vectors[second]);
    }
}

// columns × x = target인 x다. 공간이 눌려 답이 여럿이면 previous에 가장 가까운 것이다. reach는
// 섞기 전의 축의 길이다. 눌린 축에도 1e-16쯤의 길이가 남으므로 섞은 축의 길이로는 눌렸는지 알 수
// 없다.
Vec3d SolveRigTranslation(const Vec3d (&columns)[3], const Vec3d& reach, const Vec3d& target,
                          const Vec3d& previous) noexcept {
    constexpr double Flattened = 1.0e-6;
    const Vec3d normal = Cross(columns[1], columns[2]);
    const double determinant = Dot(columns[0], normal);
    if (!HasZeroRigScale(reach) &&
        math::Abs(determinant) > reach.x * reach.y * reach.z * Flattened) {
        return Vec3d(Dot(target, normal), Dot(target, Cross(columns[2], columns[0])),
                     Dot(target, Cross(columns[0], columns[1]))) /
               determinant;
    }

    // 축의 길이를 1로 맞춘 식의 최소 변화 해다. 눌리지 않은 방향으로만 previous를 고친다.
    const Vec3d axes[3] = {columns[0] * SafeRigDivide(1.0, reach.x),
                           columns[1] * SafeRigDivide(1.0, reach.y),
                           columns[2] * SafeRigDivide(1.0, reach.z)};
    const Vec3d missing =
        target - columns[0] * previous.x - columns[1] * previous.y - columns[2] * previous.z;
    const Vec3d pull(Dot(axes[0], missing), Dot(axes[1], missing), Dot(axes[2], missing));
    Vec3d rows[3];
    for (uint32 row = 0; row < 3; ++row) {
        rows[row] =
            Vec3d(Dot(axes[row], axes[0]), Dot(axes[row], axes[1]), Dot(axes[row], axes[2]));
    }

    Vec3d vectors[3];
    DiagonalizeRigMatrix(rows, vectors);
    Vec3d change = Vec3d::Zero();
    for (uint32 index = 0; index < 3; ++index) {
        const double strength = RigAxis(rows[index], index);
        if (strength > Flattened * Flattened) {
            change = change + vectors[index] * (Dot(vectors[index], pull) / strength);
        }
    }

    return previous + Vec3d(SafeRigDivide(change.x, reach.x), SafeRigDivide(change.y, reach.y),
                            SafeRigDivide(change.z, reach.z));
}

// 회전을 정규화한 value를 out에 적는다. 거짓이면 쓸 수 없는 변환이다.
bool NormalizeRigTransform(const Transform3d& value, Transform3d& out) noexcept {
    const auto rotation = value.rotation.TryNormalize();
    if (!rotation || !value.translation.IsFinite() || !value.scale.IsFinite()) {
        return false;
    }

    out = Transform3d(rotation.Value(), value.translation, value.scale);
    return true;
}

} // namespace

Transform3d RigHierarchy::OffsetLocal(uint32 element, uint32 pose) const noexcept {
    const Element& entry = elements_[element];
    const Transform3d& local = entry.poses[pose].local;
    return entry.key.kind == RigElementKind::Control
               ? PlaceRigTransform(local, controls_[entry.detail].offsets[pose])
               : local;
}

Transform3d RigHierarchy::ApplyParents(uint32 element, uint32 pose,
                                       const Transform3d& base) const noexcept {
    const RigParentBlend blend = BlendParents(element, pose);
    if (blend.single != NoElement) {
        return PlaceRigTransform(base, elements_[blend.single].poses[pose].global);
    }

    Transform3d result = base;
    if (blend.followsTranslation) {
        result.translation = blend.columns[0] * base.translation.x +
                             blend.columns[1] * base.translation.y +
                             blend.columns[2] * base.translation.z + blend.origin;
    }

    if (blend.followsRotation) {
        result.rotation = blend.rotation * MirroredRigRotation(base.rotation, blend.signs);
    }

    if (blend.followsScale) {
        result.scale = base.scale * blend.scale;
    }

    result.rotation = NormalizedRigRotation(result.rotation);
    return result;
}

Transform3d RigHierarchy::RemoveParents(uint32 element, uint32 pose, const Transform3d& global,
                                        const Transform3d& previous) const noexcept {
    const RigParentBlend blend = BlendParents(element, pose);
    if (blend.single != NoElement) {
        return RemoveRigTransform(global, elements_[blend.single].poses[pose].global, previous);
    }

    Transform3d base = global;
    if (blend.followsTranslation) {
        base.translation = SolveRigTranslation(
            blend.columns, blend.reach, global.translation - blend.origin, previous.translation);
    }

    if (blend.followsRotation) {
        base.rotation =
            MirroredRigRotation(blend.rotation.Conjugate() * global.rotation, blend.signs);
    }

    if (blend.followsScale) {
        base.scale = KeepZeroScaleAxes(Vec3d(SafeRigDivide(global.scale.x, blend.scale.x),
                                             SafeRigDivide(global.scale.y, blend.scale.y),
                                             SafeRigDivide(global.scale.z, blend.scale.z)),
                                       blend.scale, previous.scale);
    }

    base.rotation = NormalizedRigRotation(base.rotation);
    return base;
}

RigParentBlend RigHierarchy::BlendParents(uint32 element, uint32 pose) const noexcept {
    RigWeightSum sum;
    const uint32 firstLink = elements_[element].firstParent;
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        sum.Add(links_[link].weights[pose]);
    }

    RigParentBlend blend;
    blend.followsTranslation = sum.translationCount != 0;
    blend.followsRotation = sum.rotationCount != 0;
    blend.followsScale = sum.scaleCount != 0;
    RigRotationBlend rotation(sum.rotationCount);
    for (uint32 link = firstLink; link != NoElement; link = links_[link].nextParent) {
        const RigParentWeight& weight = links_[link].weights[pose];
        if (!weight.AffectsAny()) {
            continue;
        }

        if (sum.IsSingleParent()) {
            blend.single = links_[link].parent;
            return blend;
        }

        const Transform3d& parent = elements_[links_[link].parent].poses[pose].global;
        if (RigParentWeight::Affects(weight.translation)) {
            const double share = weight.translation / sum.total.translation;
            blend.columns[0] =
                blend.columns[0] +
                parent.rotation.RotateVector(Vec3d(parent.scale.x, 0.0, 0.0)) * share;
            blend.columns[1] =
                blend.columns[1] +
                parent.rotation.RotateVector(Vec3d(0.0, parent.scale.y, 0.0)) * share;
            blend.columns[2] =
                blend.columns[2] +
                parent.rotation.RotateVector(Vec3d(0.0, 0.0, parent.scale.z)) * share;
            blend.origin = blend.origin + parent.translation * share;
            blend.reach = blend.reach + parent.scale.GetAbs() * share;
        }

        if (RigParentWeight::Affects(weight.rotation)) {
            if (rotation.IsEmpty()) {
                blend.signs = RigScaleSigns(parent.scale);
            }

            rotation.Add(parent.rotation, weight.rotation / sum.total.rotation);
        }

        if (RigParentWeight::Affects(weight.scale)) {
            blend.scale = blend.scale + parent.scale * (weight.scale / sum.total.scale);
        }
    }

    blend.rotation = rotation.Result();
    return blend;
}

void RigHierarchy::UpdateGlobal(uint32 element, uint32 pose) const noexcept {
    if (elements_[element].poses[pose].isGlobalValid) {
        return;
    }

    // 부모부터 구한다. 순환이 없으므로 stack_은 요소의 수를 넘지 않는다.
    stack_.Clear();
    (void)stack_.TryPushBack(element);
    while (!stack_.IsEmpty()) {
        ROCKS_ASSERT(stack_.Size() <= elements_.Size());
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
        local = RemoveRigTransform(local, offset, previous);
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
    Transform3d normalized;
    if (!HasRigTransform(kind) || !NormalizeRigTransform(value, normalized)) {
        return false;
    }

    const uint32 index = IndexOf(pose);
    if (kind == RigElementKind::Control) {
        if (space == RigSpace::Global) {
            // 되구한 local은 반올림만큼 달라서 local끼리는 같은 값인지 알 수 없다.
            const ElementPose& state = elements_[element].poses[index];
            if (state.isGlobalValid && IsSameTransform(state.global, normalized)) {
                return true;
            }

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
        if (links_[link].weights[pose].AffectsAny() && !IsChannel(links_[link].child)) {
            UpdateGlobal(links_[link].child, pose);
        }
    }

    for (uint32 link = elements_[element].firstChild; link != NoElement;
         link = links_[link].nextChild) {
        if (!links_[link].weights[pose].AffectsAny()) {
            continue;
        }

        // 앞 local은 되구할 수 없는 축에 쓴다.
        const uint32 child = links_[link].child;
        UpdateLocal(child, pose);
        ElementPose& state = elements_[child].poses[pose];
        // 채널은 자리가 아니라 값이므로 부모가 움직여도 local을 지킨다. 채널을 따르는 요소는 없다.
        (IsChannel(child) ? state.isGlobalValid : state.isLocalValid) = false;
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

    // global이 맞는 요소는 부모의 global도 맞아야 한다. 낡은 local을 새로 구하지 않아도 된다.
    // 부모가 바뀔 때는 먼저 구하므로, 되구할 수 없는 축의 값은 낡은 local에 그대로 있다.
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

bool RigHierarchy::ResetToInitial(RigElementKind kind) noexcept {
    if (kind == RigElementKind::Curve) {
        for (Curve& curve : curves_) {
            curve = Curve{};
        }

        return true;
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
    }

    InvalidateGlobals(Current);
    return ResetParents(kind);
}

bool RigHierarchy::ResetParents(RigElementKind kind) noexcept {
    constexpr uint32 Initial = IndexOf(RigPoseKind::Initial);
    constexpr uint32 Current = IndexOf(RigPoseKind::Current);
    // 두 벌을 맞바꾼 채로 순환을 본다. 앞 가중을 따로 담아 둘 자리가 없다.
    const auto exchange = [this, kind]() noexcept {
        for (Link& link : links_) {
            if (Kind(link.child) == kind) {
                const RigParentWeight kept = link.weights[Initial];
                link.weights[Initial] = link.weights[Current];
                link.weights[Current] = kept;
            }
        }
    };
    exchange();
    bool hasCycle = false;
    for (const Link& link : links_) {
        hasCycle = hasCycle || (Kind(link.child) == kind && link.weights[Current].AffectsAny() &&
                                !(link.weights[Current] == link.weights[Initial]) &&
                                DependsOn(link.parent, link.child));
    }

    if (hasCycle) {
        exchange();
        return false;
    }

    for (Link& link : links_) {
        if (Kind(link.child) == kind) {
            link.weights[Initial] = link.weights[Current];
        }
    }

    return true;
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
