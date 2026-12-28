#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkHierarchyInput.h>

// 리타깃 시험이 함께 쓰는 뼈대다(Docs/Design/PoseRetarget 5.6절).
namespace rocks::retarget_test {

// 본을 하나씩 더해 만드는 뼈대와, 그 pose 하나다. 실패는 ready가 거짓이 된다.
//
//   TestSkeleton skeleton(names, allocator);
//   const uint32 hip = skeleton.Add("hip", -1, Vec3(0, 0, 100));
//   skeleton.Turn(hip, Quat(turn));                // pose를 바꾼다
//   Array<Transform3f> pose = skeleton.Component();
class TestSkeleton {
public:
    TestSkeleton(NamePool& names, Allocator& allocator) noexcept;

    // 본을 더하고 번호를 준다. local은 부모 기준이다.
    uint32 Add(StringView name, int32 parent, const Vec3& translation,
               const Quat& rotation = Quat::Identity(), const Vec3& scale = Vec3::One()) noexcept;

    // 뒤에 더하는 본은 가상 본이다.
    uint32 AddVirtual(StringView name, int32 parent) noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(parents.Size());
    }

    // 이름의 본 번호다. 없으면 ready가 거짓이 되고 0이다.
    uint32 Find(StringView name) noexcept;

    // pose를 기준 pose로 되돌린다.
    void ResetPose() noexcept;

    // pose에서 본을 본의 축으로 더 돌린다.
    void Turn(uint32 bone, const Quatd& rotation) noexcept;

    IkHierarchyInput Input() const noexcept;

    // local의 component 변환이다.
    Array<Transform3d> ComponentOf(Span<const Transform3f> local) noexcept;

    // pose의 component 변환이다.
    Array<Transform3f> PoseComponent() noexcept;

    NamePool& names;
    Allocator& allocator;
    Array<Name> boneNames;
    Array<int32> parents;
    Array<Transform3f> reference;
    // 시험이 바꾸는 local 변환이다. 기준 pose로 시작한다.
    Array<Transform3f> pose;
    uint32 rawBoneCount = 0;
    bool ready = true;
};

} // namespace rocks::retarget_test
