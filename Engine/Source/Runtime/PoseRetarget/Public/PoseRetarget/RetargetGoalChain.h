#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/RetargetChain.h>
#include <PoseRetarget/RetargetChainPair.h>
#include <PoseRetarget/RetargetGoalFrame.h>
#include <PoseRetarget/RetargetSkeleton.h>

namespace rocks {

// 목표 하나를 만드는 사슬 짝이다(Docs/Design/PoseRetarget 4.1절 — UE FIKChainRetargeter). 연결할 때
// 만들고 그 뒤에는 바꾸지 않는다.
class ROCKS_POSERETARGET_API RetargetGoalChain {
public:
    // goal은 RetargetGoalBindContext::GoalBones의 번호다. 두 뼈대는 이 객체보다 오래 살아야 한다.
    RetargetGoalChain(const RetargetSkeleton& source, const RetargetSkeleton& target,
                      const RetargetChainPair& pair, uint32 goal) noexcept;

    const RetargetChain& Source() const noexcept {
        return *source_;
    }

    const RetargetChain& Target() const noexcept {
        return *target_;
    }

    uint32 GoalIndex() const noexcept {
        return goal_;
    }

    // 원본 사슬이 펴진 정도에서 자리를 구할 수 있는지다. 원본의 본이 하나이거나 어느 쪽이든 두 끝의
    // 거리가 0이면 거짓이고, 그때는 BasePosition을 부르지 않는다.
    bool HasBasePosition() const noexcept {
        return reach_ > 0.0;
    }

    // 원본 끝 본의 지금 변환이다.
    const Transform3d& SourceEnd(const RetargetGoalFrame& frame) const noexcept;

    // 원본 사슬을 붙이는 대상의 자리다. 골반을 설정으로 옮긴 것 가운데 IK가 따라가지 않는 만큼은
    // 뺀다.
    Vec3d Root(const RetargetGoalFrame& frame) const noexcept;

    // 기본 목표의 자리와 회전이다. 회전은 두 리타깃 pose의 차이를 고친 것이다.
    Vec3d BasePosition(const RetargetGoalFrame& frame) const noexcept;
    Quatd BaseRotation(const RetargetGoalFrame& frame) const noexcept;

private:
    const RetargetChain* source_;
    const RetargetChain* target_;
    uint32 goal_;
    // 원본에서 잰 거리를 대상에서 잰 거리로 바꾸는 비율이다. 0이면 구할 수 없다.
    double reach_ = 0.0;
    // 원본의 끝 회전에 곱하면 대상의 끝 회전이 된다(리타깃 pose).
    Quatd toTarget_;
};

} // namespace rocks
