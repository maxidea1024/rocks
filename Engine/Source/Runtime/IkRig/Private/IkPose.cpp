#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkPose.h>

namespace rocks {

namespace {

// 이보다 먼 자리나 큰 크기는 받지 않는다(cm). 부모와의 차이나 부모의 크기로 나눈 local도 float에
// 담겨야 한다.
constexpr double MaximumIkCoordinate = 1.0e18;

bool IsStorableIkVector(const Vec3d& vector) noexcept {
    return vector.IsFinite() && vector.GetAbs().MaxComponent() <= MaximumIkCoordinate;
}

bool IsStorableIkTransform(const Transform3d& component) noexcept {
    return IsStorableIkVector(component.translation) && component.rotation.IsFinite() &&
           IsStorableIkVector(component.scale);
}

// 상대 변환을 구할 때 0으로 보는 크기가 있는지 본다(Transform3d::RelativeToDiscardShear와 같은
// 기준).
bool HasZeroIkScale(const Vec3d& scale) noexcept {
    return scale.GetAbs().MinComponent() <= math::SmallNumber<double>;
}

} // namespace

IkPose::IkPose(Allocator& allocator) noexcept
    : evaluated_(allocator), local_(allocator), component_(allocator) {
}

Result<void> IkPose::Prepare(const IkHierarchy& hierarchy) noexcept {
    const uint32 count = hierarchy.BoneCount();
    // 자리를 모두 얻은 뒤에 바꾼다.
    if (auto reserved = local_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = evaluated_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto sized = component_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = local_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = evaluated_.TryResize(count); !sized) {
        return sized;
    }

    hierarchy_ = &hierarchy;
    return Result<void>::Success();
}

void IkPose::Load(Span<const Transform3f> local) noexcept {
    ROCKS_ASSERT(hierarchy_ != nullptr && local.Size() == local_.Size());
    for (uint32 bone = 0; bone < local_.Size(); ++bone) {
        LoadBone(bone, local[bone]);
    }
}

void IkPose::Load(Span<const Transform3f> local, Span<const uint16> evaluated) noexcept {
    ROCKS_ASSERT(hierarchy_ != nullptr && local.Size() == local_.Size());
    for (bool& isEvaluated : evaluated_) {
        isEvaluated = false;
    }

    for (const uint16 bone : evaluated) {
        LoadBone(bone, local[bone]);
    }
}

void IkPose::LoadBone(uint32 bone, const Transform3f& local) noexcept {
    const int32 parent = hierarchy_->ParentIndex(bone);
    ROCKS_ASSERT(parent < 0 || evaluated_[static_cast<usize>(parent)]);
    evaluated_[bone] = true;
    local_[bone] = local.ToTransform3d();
    UpdateComponent(bone);
}

void IkPose::Store(Span<Transform3f> local) const noexcept {
    ROCKS_ASSERT(local.Size() == local_.Size());
    for (usize bone = 0; bone < local_.Size(); ++bone) {
        if (evaluated_[bone]) {
            local[bone] = local_[bone].RoundToTransform3f();
        }
    }
}

bool IkPose::MoveBone(uint32 bone, const Transform3d& component) noexcept {
    ROCKS_ASSERT(evaluated_[bone]);
    if (!IsStorableIkTransform(component)) {
        return false;
    }

    component_[bone] = component;
    UpdateLocal(bone);
    for (const uint32 below : hierarchy_->Descendants(bone)) {
        if (evaluated_[below]) {
            UpdateComponent(below);
        }
    }

    return true;
}

bool IkPose::MoveBoneOnly(uint32 bone, const Transform3d& component) noexcept {
    ROCKS_ASSERT(evaluated_[bone]);
    // 크기에 0이 있으면 자식을 제자리에 둘 수 없다.
    if (HasZeroIkScale(component.scale)) {
        return MoveBone(bone, component);
    }

    if (!IsStorableIkTransform(component)) {
        return false;
    }

    component_[bone] = component;
    UpdateLocal(bone);
    // 바로 아래의 자식만 부모가 바뀌었다. 그 아래는 부모와 함께 제자리다.
    for (const uint32 below : hierarchy_->Descendants(bone)) {
        if (evaluated_[below] && hierarchy_->ParentIndex(below) == static_cast<int32>(bone)) {
            UpdateLocal(below);
        }
    }

    return true;
}

bool IkPose::MoveBones(Span<const uint32> bones, Span<const Vec3d> positions,
                       Span<const Quatd> rotations) noexcept {
    ROCKS_ASSERT(!bones.IsEmpty() && positions.Size() == bones.Size() &&
                 rotations.Size() == bones.Size());
    for (usize index = 0; index < bones.Size(); ++index) {
        if (!IsStorableIkVector(positions[index]) || !rotations[index].IsFinite()) {
            return false;
        }
    }

    const auto place = [&](usize index) noexcept {
        ROCKS_ASSERT(evaluated_[bones[index]]);
        Transform3d& component = component_[bones[index]];
        component.translation = positions[index];
        component.rotation = rotations[index];
        UpdateLocal(bones[index]);
    };
    place(0);
    // 부모가 늘 먼저 나오므로 한 번 훑으면 된다.
    usize next = 1;
    for (const uint32 below : hierarchy_->Descendants(bones[0])) {
        if (next < bones.Size() && below == bones[next]) {
            place(next);
            ++next;
        } else if (evaluated_[below]) {
            UpdateComponent(below);
        }
    }

    ROCKS_ASSERT(next == bones.Size());
    return true;
}

void IkPose::UpdateLocal(uint32 bone) noexcept {
    const int32 parent = hierarchy_->ParentIndex(bone);
    if (parent < 0) {
        local_[bone] = component_[bone];
        return;
    }

    const Transform3d& parentComponent = component_[static_cast<usize>(parent)];
    if (HasZeroIkScale(parentComponent.scale)) {
        UpdateComponent(bone);
    } else {
        local_[bone] = component_[bone].RelativeToDiscardShear(parentComponent);
    }
}

void IkPose::UpdateComponent(uint32 bone) noexcept {
    const int32 parent = hierarchy_->ParentIndex(bone);
    component_[bone] = parent < 0 ? local_[bone]
                                  : Transform3d::MultiplyDiscardShear(
                                        local_[bone], component_[static_cast<usize>(parent)]);
}

} // namespace rocks
