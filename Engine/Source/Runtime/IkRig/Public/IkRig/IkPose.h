#pragma once

#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <IkRig/IkHierarchy.h>

namespace rocks {

// 솔버가 고치는 pose다(Docs/Design/IkRig 2.2절 — UE FIKRigSkeleton). 본마다 local(부모 기준)과
// component(메시 기준) 변환을 갖고, 본을 옮기는 함수는 둘을 늘 함께 맞춘다. 그래서 앞 솔버의
// 결과가 뒤 솔버에서 되돌아가지 않는다. 계산은 double로 한다. 한 스레드에서만 쓴다.
//
//   IkPose pose(allocator);
//   if (auto prepared = pose.Prepare(hierarchy); !prepared) { ... }   // 메시가 바뀔 때만
//   pose.Load(local, required.Evaluate());
//   ... 솔버들 ...
//   pose.Store(local);
class ROCKS_IKRIG_API IkPose {
public:
    explicit IkPose(Allocator& allocator) noexcept;
    IkPose(IkPose&&) noexcept = default;
    IkPose& operator=(IkPose&&) noexcept = default;

    // 본의 자리를 잡는다. 값은 Load가 채운다. hierarchy는 이 객체보다 오래 살아야 한다. 오류:
    // OutOfMemory(앞의 내용이 남는다).
    Result<void> Prepare(const IkHierarchy& hierarchy) noexcept;

    // Prepare를 부른 뒤에만 쓴다.
    const IkHierarchy& Hierarchy() const noexcept {
        return *hierarchy_;
    }

    // 입력 pose를 받는다. local의 길이는 본 수와 같아야 한다. 모든 본을 계산한다.
    void Load(Span<const Transform3f> local) noexcept;

    // evaluated의 본만 받는다. 나머지 칸은 읽지 않는다. evaluated는 오름차순이고 부모를 모두
    // 포함해야 한다(RequiredBones::Evaluate). 다음 Load까지 나머지 본은 없는 것과 같다.
    void Load(Span<const Transform3f> local, Span<const uint16> evaluated) noexcept;

    // 결과를 내보낸다. local의 길이는 본 수와 같아야 한다. 계산하지 않는 본의 칸은 쓰지 않는다.
    // 움직이지 않은 본은 받은 값 그대로다.
    void Store(Span<Transform3f> local) const noexcept;

    // 마지막 Load가 계산하기로 한 본인지다. 아래의 함수들은 이런 본에만 쓴다.
    bool IsEvaluated(uint32 bone) const noexcept {
        return evaluated_[bone];
    }

    const Transform3d& Local(uint32 bone) const noexcept {
        ROCKS_ASSERT(evaluated_[bone]);
        return local_[bone];
    }

    const Transform3d& Component(uint32 bone) const noexcept {
        ROCKS_ASSERT(evaluated_[bone]);
        return component_[bone];
    }

    // 아래 셋은 본을 옮긴다. 자리는 component 공간이고 회전은 길이가 1이어야 한다. 옮길 자리가
    // 유한하지 않거나 float으로 담을 수 없으면 아무것도 바꾸지 않고 거짓을 준다. 부모의 크기에
    // 0이 있는 본은 local을 구할 수 없어 옮기지 않고 부모를 따라간다.

    // 본 하나를 옮긴다. 아래의 본이 모두 따라 움직인다.
    bool MoveBone(uint32 bone, const Transform3d& component) noexcept;

    // 본 하나만 옮긴다. 자식은 component 공간에서 제자리에 있다. 본의 크기에 0이 있으면 그럴 수
    // 없어 자식이 따라 움직인다.
    bool MoveBoneOnly(uint32 bone, const Transform3d& component) noexcept;

    // 본 여럿을 한꺼번에 옮긴다. bones의 첫 본은 나머지의 조상이고, 나머지는 그 본의
    // IkHierarchy::Descendants와 같은 차례여야 한다(조상에서 자손으로 내려가는 사슬은 늘 그렇다).
    // 크기 변환은 그대로다. bones에 없는 자손은 부모를 따라 움직인다.
    bool MoveBones(Span<const uint32> bones, Span<const Vec3d> positions,
                   Span<const Quatd> rotations) noexcept;

private:
    // component에 맞게 local을 다시 구한다.
    void UpdateLocal(uint32 bone) noexcept;

    // local에 맞게 component를 다시 구한다.
    void UpdateComponent(uint32 bone) noexcept;

    // 본 하나를 받는다. 부모를 먼저 받았어야 한다.
    void LoadBone(uint32 bone, const Transform3f& local) noexcept;

    const IkHierarchy* hierarchy_ = nullptr;
    Array<bool> evaluated_;
    Array<Transform3d> local_;
    Array<Transform3d> component_;
};

} // namespace rocks
