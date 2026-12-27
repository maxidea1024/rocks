#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkPose.h>

namespace rocks {

namespace {

// 내보낼 때 float으로 담을 수 있는 자리인지 본다.
bool IsStorableIkPosition(const Vec3d& position) noexcept {
    return Vec3(position).IsFinite();
}

// 상대 변환을 구할 때 0으로 보는 크기가 있는지 본다(Transform3d::RelativeToDiscardShear와 같은
// 기준).
bool HasZeroIkScale(const Vec3d& scale) noexcept {
    return scale.GetAbs().MinComponent() <= math::SmallNumber<double>;
}

} // namespace

IkPose::IkPose(Allocator& allocator) noexcept : local_(allocator), component_(allocator) {
}

Result<void> IkPose::Prepare(const IkHierarchy& hierarchy) noexcept {
    const uint32 count = hierarchy.BoneCount();
    if (auto reserved = local_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto sized = component_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = local_.TryResize(count); !sized) {
        return sized;
    }

    hierarchy_ = &hierarchy;
    return Result<void>::Success();
}

void IkPose::Load(Span<const Transform3f> local) noexcept {
    ROCKS_ASSERT(hierarchy_ != nullptr && local.Size() == local_.Size());
    for (uint32 bone = 0; bone < local_.Size(); ++bone) {
        local_[bone] = local[bone].ToTransform3d();
        UpdateComponent(bone);
    }
}

void IkPose::Store(Span<Transform3f> local) const noexcept {
    ROCKS_ASSERT(local.Size() == local_.Size());
    for (usize bone = 0; bone < local_.Size(); ++bone) {
        local[bone] = local_[bone].RoundToTransform3f();
    }
}

bool IkPose::MoveBone(uint32 bone, const Transform3d& component) noexcept {
    if (!IsStorableIkPosition(component.translation) || !component.rotation.IsFinite()) {
        return false;
    }

    component_[bone] = component;
    UpdateLocal(bone);
    for (const uint32 below : hierarchy_->Descendants(bone)) {
        UpdateComponent(below);
    }

    return true;
}

bool IkPose::MoveBoneOnly(uint32 bone, const Transform3d& component) noexcept {
    if (!IsStorableIkPosition(component.translation) || !component.rotation.IsFinite()) {
        return false;
    }

    component_[bone] = component;
    UpdateLocal(bone);
    // 바로 아래의 자식만 부모가 바뀌었다. 그 아래는 부모와 함께 제자리다.
    for (const uint32 below : hierarchy_->Descendants(bone)) {
        if (hierarchy_->ParentIndex(below) == static_cast<int32>(bone)) {
            UpdateLocal(below);
        }
    }

    return true;
}

bool IkPose::MoveChain(Span<const uint32> chain, Span<const Vec3d> positions,
                       Span<const Quatd> rotations) noexcept {
    ROCKS_ASSERT(!chain.IsEmpty() && positions.Size() == chain.Size() &&
                 rotations.Size() == chain.Size());
    for (usize link = 0; link < chain.Size(); ++link) {
        if (!IsStorableIkPosition(positions[link]) || !rotations[link].IsFinite()) {
            return false;
        }
    }

    for (usize link = 0; link < chain.Size(); ++link) {
        Transform3d& component = component_[chain[link]];
        component.translation = positions[link];
        component.rotation = rotations[link];
        UpdateLocal(chain[link]);
    }

    // 가지의 차례에서 사슬의 본은 사슬의 차례대로 나온다.
    usize link = 1;
    for (const uint32 below : hierarchy_->Descendants(chain[0])) {
        if (link < chain.Size() && below == chain[link]) {
            ++link;
            continue;
        }

        UpdateComponent(below);
    }

    return true;
}

void IkPose::UpdateLocal(uint32 bone) noexcept {
    const int32 parent = hierarchy_->ParentIndex(bone);
    if (parent < 0) {
        local_[bone] = component_[bone];
        return;
    }

    const Transform3d& parentComponent = component_[static_cast<usize>(parent)];
    if (!HasZeroIkScale(parentComponent.scale)) {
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
