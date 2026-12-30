#pragma once

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkHierarchyInput.h>

namespace rocks {

// 메시의 본을 IkRig와 PoseRetarget이 읽는 모양으로 모은 것이다. 연결을 만드는 동안만 둔다.
//
//   SkeletonHierarchy hierarchy(allocator);
//   if (auto filled = hierarchy.Fill(context.Bones()); !filled) { return filled; }
//   auto bound = BindIkRig(rig, hierarchy.Input(), allocator);
class SkeletonHierarchy {
public:
    explicit SkeletonHierarchy(Allocator& allocator) noexcept
        : names_(allocator), parents_(allocator) {
    }

    // bones는 Input을 쓰는 동안 살아 있어야 한다. 오류: 할당 실패.
    Result<void> Fill(const PoseSkeleton& bones) noexcept {
        if (auto sized = names_.TryResize(bones.BoneCount()); !sized) {
            return sized;
        }

        if (auto sized = parents_.TryResize(bones.BoneCount()); !sized) {
            return sized;
        }

        for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
            names_[bone] = bones.BoneName(bone);
            parents_[bone] = bones.ParentIndex(bone);
        }

        bones_ = &bones;
        return Result<void>::Success();
    }

    // Fill 뒤에만 부른다. 이 객체와 bones가 살아 있는 동안 유효하다.
    IkHierarchyInput Input() const noexcept {
        return {.names = names_.View(),
                .parents = parents_.View(),
                .referenceLocal = bones_->ReferenceLocal(),
                .rawBoneCount = bones_->RawBoneCount()};
    }

private:
    Array<Name> names_;
    Array<int32> parents_;
    const PoseSkeleton* bones_ = nullptr;
};

} // namespace rocks
