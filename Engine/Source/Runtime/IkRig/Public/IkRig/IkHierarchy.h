#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkHierarchyInput.h>

namespace rocks {

// IK 풀이가 보는 뼈대의 모양이다(Docs/Design/IkRig 2.2절). 메시마다 하나를 만들어 여러 IkPose와
// 솔버가 함께 쓴다. 만든 뒤에는 바꾸지 않으므로 여러 스레드가 함께 읽어도 된다.
//
//   IkHierarchy hierarchy(allocator);
//   if (auto built = hierarchy.Build(input); !built) { ... }
//   const int32 foot = hierarchy.FindBone(names.leftFoot);
class ROCKS_IKRIG_API IkHierarchy {
public:
    explicit IkHierarchy(Allocator& allocator) noexcept;
    IkHierarchy(IkHierarchy&&) noexcept = default;
    IkHierarchy& operator=(IkHierarchy&&) noexcept = default;

    // input의 배열을 복사한다. 오류: 배열의 길이가 다르거나, 부모가 자식보다 뒤거나, 기준 pose가
    // 유한하지 않으면 InvalidArgument. OutOfMemory. 실패하면 앞의 내용이 남는다.
    Result<void> Build(const IkHierarchyInput& input) noexcept;

    // input으로 Build한 것과 같은지다. 이름, 부모, 기준 pose, 가상 본의 수를 모두 본다. O(본 수).
    bool Matches(const IkHierarchyInput& input) const noexcept;

    // 본의 수와 차례, 이름과 부모가 같은지다. 기준 pose는 보지 않는다. O(본 수).
    bool HasSameBones(const IkHierarchy& other) const noexcept;

    uint32 BoneCount() const noexcept {
        return static_cast<uint32>(parents_.Size());
    }

    // 부모 번호다. 루트는 −1이다.
    int32 ParentIndex(uint32 bone) const noexcept {
        return parents_[bone];
    }

    Name BoneName(uint32 bone) const noexcept {
        return names_[bone];
    }

    // 이름의 본 번호다. 없거나 빈 이름이면 −1이다. O(본 수).
    int32 FindBone(Name name) const noexcept;

    bool IsVirtual(uint32 bone) const noexcept {
        return bone >= rawBoneCount_;
    }

    // ancestor가 bone의 조상이거나 같은 본이면 참이다.
    bool IsAncestorOrSelf(uint32 ancestor, uint32 bone) const noexcept;

    // bone 아래의 모든 본이다. 부모가 자식보다 앞이고, 한 가지의 본은 이어져 있다.
    Span<const uint32> Descendants(uint32 bone) const noexcept;

    // ancestor에서 bone까지 이어지는 본을 조상부터 out에 담는다. out의 앞 내용은 지운다. ancestor는
    // bone의 조상이거나 같은 본이어야 한다. 오류: OutOfMemory.
    Result<void> GatherPath(uint32 ancestor, uint32 bone, Array<uint32>& out) const noexcept;

    // 기준 pose의 component 변환이다.
    const Transform3d& ReferenceComponent(uint32 bone) const noexcept {
        return referenceComponent_[bone];
    }

private:
    Array<Name> names_;
    Array<int32> parents_;
    Array<Transform3d> referenceComponent_;
    // 가지를 따라 늘어놓은 본(깊이 우선)과, 본마다의 자리와 가지의 본 수(자기 포함)다.
    Array<uint32> order_;
    Array<uint32> place_;
    Array<uint32> branchSize_;
    uint32 rawBoneCount_ = 0;
};

} // namespace rocks
