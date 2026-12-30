#include "BonePoseSolver.h"

#include "BoneOffsetMath.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <SkeletonView/SkeletonPose.h>

namespace rocks::editor {

namespace bone_pose_solver_file {

namespace {

// 이 차이까지는 여러 본의 값을 같은 값으로 보인다(UE FMath::IsNearlyEqual의 KINDA_SMALL_NUMBER).
constexpr double SharedTolerance = 1.0e-4;
// 비율을 잴 수 있는 가장 작은 배율이다(ui::TransformScaleRatioEpsilon과 같다).
constexpr double RatioEpsilon = 1.0e-4;
// 메시 공간의 float 자리에서 되짚은 값이 기준 자세와 이만큼만 다르면 기준 자세의 값이다. 기준
// 자세의 숫자가 "10.000002"처럼 보이지 않게 한다.
constexpr double ReferenceLocationTolerance = 1.0e-3;
constexpr double ReferenceTolerance = 1.0e-5;
// 원점에서 멀면 float의 간격이 위의 허용 오차보다 크다. 자리의 크기에 곱한다(float 간격 1.2e-7의
// 몇 배).
constexpr double PlaceRounding = 5.0e-7;

Vec3d ToVector(const TransformRowNumbers& numbers) noexcept {
    return Vec3d(numbers.components[0], numbers.components[1], numbers.components[2]);
}

TransformRowNumbers ToNumbers(const Vec3d& vector) noexcept {
    return {.components = {vector.x, vector.y, vector.z}};
}

Transform Combine(const Transform& first, const Transform& second) noexcept {
    return Transform3d::MultiplyDiscardShear(first.ToTransform3d(), second.ToTransform3d())
        .ToTransform();
}

double DivideOrKeep(double value, double scale, double kept) noexcept {
    return math::Abs(scale) > BoneScaleEpsilon ? value / scale : kept;
}

// value를 scale로 나눈다. 배율이 0인 축은 kept의 값이다.
Vec3d DivideOrKeep(const Vec3d& value, const Vec3d& scale, const Vec3d& kept) noexcept {
    return Vec3d(DivideOrKeep(value.x, scale.x, kept.x), DivideOrKeep(value.y, scale.y, kept.y),
                 DivideOrKeep(value.z, scale.z, kept.z));
}

// 점 point를 frame에서 본 자리다. 배율이 0인 축은 kept의 값이다.
Vec3d PointIn(const Transform& frame, const Vec3d& point, const Vec3d& kept) noexcept {
    return DivideOrKeep(frame.rotation.UnrotateVector(point - frame.translation), frame.scale,
                        kept);
}

// 회전 turn을 frame에서 본 회전이다.
Quatd TurnIn(const Transform& frame, const Quatd& turn) noexcept {
    return MirrorTurn(frame.rotation.Conjugate() * turn, frame.scale);
}

bool HasZeroScale(const Vec3d& scale) noexcept {
    return math::Abs(scale.x) <= BoneScaleEpsilon || math::Abs(scale.y) <= BoneScaleEpsilon ||
           math::Abs(scale.z) <= BoneScaleEpsilon;
}

double LargestOf(const Vec3d& vector) noexcept {
    return math::Max(math::Abs(vector.x), math::Max(math::Abs(vector.y), math::Abs(vector.z)));
}

// place는 local을 되짚은 메시 공간의 자리다.
bool IsNearReference(const Transform& local, const Transform& reference,
                     const Vec3d& place) noexcept {
    const double location = math::Max(ReferenceLocationTolerance, LargestOf(place) * PlaceRounding);
    const double scale = ReferenceTolerance * math::Max(1.0, LargestOf(reference.scale));
    return local.translation.Equals(reference.translation, location) &&
           local.scale.Equals(reference.scale, scale) &&
           AngularDistance(local.rotation, reference.rotation) <= ReferenceTolerance;
}

} // namespace

} // namespace bone_pose_solver_file

using namespace bone_pose_solver_file;

TransformRowNumbers ReadTransformRow(const Transform& transform, ui::TransformRow row) noexcept {
    switch (row) {
    case ui::TransformRow::Location:
        return ToNumbers(transform.translation);
    case ui::TransformRow::Rotation: {
        const auto rotation = Rotator<double>::TryFromQuaternion(transform.rotation);
        return rotation ? TransformRowNumbers{.components = {rotation.Value().roll,
                                                             rotation.Value().pitch,
                                                             rotation.Value().yaw}}
                        : TransformRowNumbers{};
    }
    case ui::TransformRow::Scale:
        return ToNumbers(transform.scale);
    case ui::TransformRow::Count:
        break;
    }

    return {};
}

void SharedRowNumbers::Add(const TransformRowNumbers& numbers, ui::TransformRow row) noexcept {
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        const double value = numbers.components[index];
        if (!any_) {
            components_[index] = value;
            continue;
        }

        if (!components_[index].HasValue()) {
            continue;
        }

        const double gap = value - components_[index].Value();
        const double difference =
            row == ui::TransformRow::Rotation ? Rotator<double>::NormalizeAxis(gap) : gap;
        if (math::Abs(difference) > SharedTolerance) {
            components_[index].Reset();
        }
    }

    any_ = true;
}

Result<void> BonePoseSolver::Build(const SkeletonPose& pose,
                                   Span<const PreviewBoneOffset> offsets) noexcept {
    pose_ = &pose;
    const Span<const SkeletonJoint> joints = pose.Joints();
    for (Array<Transform>* const array : {&animated_, &offsets_, &locals_, &places_}) {
        array->Clear();
        if (auto resized = array->TryResize(joints.Size()); !resized) {
            return resized;
        }
    }

    for (const PreviewBoneOffset& offset : offsets) {
        const uint32 joint = pose.Find({.kind = SkeletonItemKind::Bone, .name = offset.bone});
        // 메시에 없는 본의 자세는 상태에만 남는다.
        if (joint != NoSkeletonJoint) {
            offsets_[joint] = offset.offset;
        }
    }

    for (uint32 joint = 0; joint < joints.Size(); ++joint) {
        const int32 parent = joints[joint].parent;
        const Transform& reference = pose.References()[joint];
        const Transform& base = pose.Bases()[joint];
        Transform local = base;
        if (parent >= 0) {
            const Transform& frame = pose.Transforms()[static_cast<usize>(parent)];
            // 배율이 0인 부모 아래에서는 자리로 되짚을 수 없다.
            local = HasZeroScale(frame.scale) ? reference
                                              : local.ToTransform3d()
                                                    .RelativeToDiscardShear(frame.ToTransform3d())
                                                    .ToTransform();
        }

        animated_[joint] = IsNearReference(local, reference, base.translation) ? reference : local;
        Resolve(joint);
    }

    return Result<void>::Success();
}

Transform BonePoseSolver::ParentPlace(uint32 joint) const noexcept {
    const int32 parent = pose_->Joints()[joint].parent;
    return parent >= 0 ? places_[static_cast<usize>(parent)] : Transform();
}

void BonePoseSolver::Resolve(uint32 joint) noexcept {
    locals_[joint] = Combine(offsets_[joint], animated_[joint]);
    places_[joint] = Combine(locals_[joint], ParentPlace(joint));
}

bool BonePoseSolver::IsShared(Span<const uint32> joints, const BonePoseEdit& edit) const noexcept {
    SharedRowNumbers shared;
    for (const uint32 joint : joints) {
        if (joint < locals_.Size()) {
            shared.Add(ReadTransformRow(edit.world ? places_[joint] : locals_[joint], edit.row),
                       edit.row);
        }
    }

    TransformRowNumbers wanted;
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        wanted.components[index] = edit.components[index].ValueOr(0.0);
    }

    // 한 번 갈린 성분은 비어 있다.
    shared.Add(wanted, edit.row);
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        if (edit.components[index].HasValue() && !shared.Components()[index].HasValue()) {
            return false;
        }
    }

    return true;
}

Result<void> BonePoseSolver::Edit(Span<const uint32> joints, Span<const BonePoseEdit> edits,
                                  Array<PreviewBoneOffset>& changes) noexcept {
    // 본이 하나면 보이는 값이 곧 그 본의 값이라 Apply가 가린다.
    bool needed = joints.Size() <= 1;
    for (const BonePoseEdit& edit : edits) {
        needed = needed || !edit.unlessShared || !IsShared(joints, edit);
    }

    if (!needed) {
        return Result<void>::Success();
    }

    Array<bool> edited(changes.GetAllocator());
    if (auto resized = edited.TryResize(locals_.Size()); !resized) {
        return resized;
    }

    for (const uint32 joint : joints) {
        if (joint < edited.Size()) {
            const SkeletonItemRef& ref = pose_->Joints()[joint].ref;
            edited[joint] = ref.kind == SkeletonItemKind::Bone && !ref.name.IsNone();
        }
    }

    if (auto reserved = changes.TryReserve(changes.Size() + joints.Size()); !reserved) {
        return reserved;
    }

    // 부모의 번호가 언제나 작으므로 차례로 셈하면 자식은 고친 부모를 본다.
    for (uint32 joint = 0; joint < locals_.Size(); ++joint) {
        Resolve(joint);
        if (!edited[joint]) {
            continue;
        }

        for (const BonePoseEdit& edit : edits) {
            Apply(joint, edit);
            Resolve(joint);
        }

        if (auto added = changes.TryPushBack(
                {.bone = pose_->Joints()[joint].ref.name, .offset = offsets_[joint]});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void BonePoseSolver::Apply(uint32 joint, const BonePoseEdit& edit) noexcept {
    const TransformRowNumbers shown =
        ReadTransformRow(edit.world ? places_[joint] : locals_[joint], edit.row);
    TransformRowNumbers wanted = shown;
    bool changed = false;
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        if (!edit.components[index].HasValue()) {
            continue;
        }

        const double value = edit.components[index].Value();
        const double old = shown.components[index];
        changed = changed || value != old;
        wanted.components[index] = value;
        if (!edit.keepRatio || math::Abs(old) <= RatioEpsilon) {
            continue;
        }

        for (uint32 other = 0; other < ui::TransformComponentCount; ++other) {
            if (other != index) {
                wanted.components[other] = value * (shown.components[other] / old);
            }
        }
    }

    // 같은 값을 다시 셈해 생긴 오차가 바뀐 것으로 보이지 않게 한다.
    if (!changed) {
        return;
    }

    const Transform parent = ParentPlace(joint);
    const Transform& animated = animated_[joint];
    const Transform& local = locals_[joint];
    Transform& offset = offsets_[joint];
    switch (edit.row) {
    case ui::TransformRow::Location: {
        const Vec3d place =
            edit.world ? PointIn(parent, ToVector(wanted), local.translation) : ToVector(wanted);
        offset.translation = PointIn(animated, place, offset.translation);
        return;
    }
    case ui::TransformRow::Rotation: {
        const Quatd rotation =
            Rotator<double>(wanted.components[1], wanted.components[2], wanted.components[0])
                .ToQuaternion();
        const Quatd turn = edit.world ? TurnIn(parent, rotation) : rotation;
        const auto normalized = TurnIn(animated, turn).TryNormalize();
        offset.rotation = normalized ? normalized.Value() : offset.rotation;
        return;
    }
    case ui::TransformRow::Scale: {
        const Vec3d scale = edit.world ? DivideOrKeep(ToVector(wanted), parent.scale, local.scale)
                                       : ToVector(wanted);
        offset.scale = DivideOrKeep(scale, animated.scale, offset.scale);
        return;
    }
    case ui::TransformRow::Count:
        return;
    }
}

} // namespace rocks::editor
