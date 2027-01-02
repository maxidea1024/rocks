#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <IkRig/IkHierarchy.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetargetTools/RetargetAlignSide.h>

namespace rocks::retarget_edit_detail {

// 이보다 적게 돌린 회전은 리타깃 pose에 적지 않는다(라디안, 0.05도).
bool IsLeastTurn(const Quatd& rotation) noexcept;

// 뼈대의 본을 리타깃 pose로 세운 것이다. 본을 돌리면 자손도 바로 따라온다. 세우는 계산은
// RetargetSkeleton과 같고, 원본의 크기 설정만 곱하지 않는다.
class PosedSkeleton {
public:
    explicit PosedSkeleton(Allocator& allocator) noexcept;

    // side의 뼈대를 pose로 세운다. null이면 기준 pose다. side.pose는 쓰지 않는다. side와 pose가
    // 가리키는 것은 이 객체보다 오래 살아야 한다. 한 번만 부른다. 오류: InvalidArgument(뼈대가
    // 없거나 본 수가 다름), OutOfMemory.
    Result<void> Build(const RetargetAlignSide& side, const RetargetPose* pose) noexcept;

    const IkHierarchy& Bones() const noexcept {
        return *bones_;
    }

    // 골반의 번호다. 메시에 없으면 −1이다.
    int32 Pelvis() const noexcept {
        return pelvis_;
    }

    const Transform3d& Component(uint32 bone) const noexcept {
        return component_[bone];
    }

    // 메시의 기준 pose다.
    const Transform3d& ReferenceComponent(uint32 bone) const noexcept {
        return referenceComponent_[bone];
    }

    // 부모에서 본 회전이다.
    Quatd LocalRotation(uint32 bone) const noexcept {
        return referenceRotation_[bone] * turn_[bone];
    }

    // 부모의 component 회전이다. 루트이면 돌지 않은 것이다.
    Quatd ParentRotation(uint32 bone) const noexcept;

    // bone의 부모에서 본 회전을 rotation으로 만든다. 단위 회전이어야 한다.
    void SetLocalRotation(uint32 bone, const Quatd& rotation) noexcept;

    // 지금의 pose다. 돌린 본은 새 줄이고, 나머지는 세울 때 쓴 pose의 줄을 값 그대로 옮긴다. 줄의
    // 차례는 뼈대의 차례이고 메시에 없는 본은 끝이다. 골반의 이동은 세울 때의 것이다. 이름은 적지
    // 않는다. 오류: OutOfMemory.
    Result<void> Write(RetargetPose& out) const noexcept;

private:
    Result<void> ReadPose(const RetargetPose& pose) noexcept;
    void PlacePelvis(const Vec3& offset) noexcept;
    void UpdateComponent(uint32 bone) noexcept;

    const IkHierarchy* bones_ = nullptr;
    const RetargetPose* pose_ = nullptr;
    int32 pelvis_ = -1;
    // 메시의 기준 pose의 local 변환이다. 골반의 자리만 옮겨져 있다.
    Array<Transform3d> local_;
    Array<Transform3d> referenceComponent_;
    Array<Transform3d> component_;
    Array<Quatd> referenceRotation_;
    // 기준 회전 뒤에 더 돌리는 회전이다(RetargetBoneRotation::rotation).
    Array<Quatd> turn_;
    Array<uint8> isChanged_;
    // pose_의 줄마다의 본 번호다. 메시에 없으면 −1이다.
    Array<int32> rowBones_;
};

} // namespace rocks::retarget_edit_detail
