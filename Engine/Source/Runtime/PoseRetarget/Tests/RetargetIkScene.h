#pragma once

#include "../Private/IkRetargetStep.h"
#include "RetargetProbeStep.h"
#include "RetargetReachSolver.h"
#include "RetargetTestScene.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>

namespace rocks::retarget_test {

// 골반과 사슬을 옮긴 뒤 IK를 푸는 장면이다. 솔버는 ReachSolver라 목표가 켜진 본은 목표의 자리에
// 있다.
//
//   IkScene scene(seed);
//   scene.AddLimbGoals();                               // 손과 발끝의 목표
//   scene.AddGoalStep(OffsetGoalStep::Make(settings, scene.allocator));
//   REQUIRE(scene.BindWithIk());
//   scene.PoseSource();
//   (void)scene.Run();
//   CHECK(scene.result[scene.target.Find("hand_l")] ... scene.before[...]);
class IkScene : public RetargetScene {
public:
    // 두 몸의 뼈의 길이와 축이 무작위로 다르다. chainRotation은 사슬 step이 원본의 회전을 옮기는
    // 정도다. 1보다 작으면 손과 발의 회전이 목표와 다르다.
    explicit IkScene(uint64 seed, const PelvisRetargetSettings& pelvis = {},
                     float chainRotation = 1.0f) noexcept;

    // 두 rig의 리타깃 pose에서 루트가 아닌 모든 본을 무작위로 돌린다.
    void TurnRetargetPoses() noexcept;

    // 대상 사슬에 목표를 적고, rig의 bone에 놓는다.
    void AddGoal(StringView chain, StringView goal, StringView bone) noexcept;

    // 대상 사슬에 목표의 이름만 적는다.
    void NameGoal(StringView chain, StringView goal) noexcept;

    // goal_arm_l, goal_arm_r, goal_leg_l, goal_leg_r다. 사슬의 끝 본에 있다.
    void AddLimbGoals() noexcept;

    void AddGoalStep(Result<UniquePtr<RetargetGoalStep>> step,
                     int32 lodLimit = EveryRetargetLod) noexcept;

    // 지금까지 더한 것으로 IK step을 만든다. solvers가 비어 있으면 ReachSolver를 넣는다. 실패하면
    // 비어 있다.
    UniquePtr<RetargetStep> MakeIkStep() noexcept;

    // pose를 보는 step과 IK step을 넣고 연결한다.
    bool BindWithIk() noexcept;

    // 원본을 무작위로 움직인다.
    void PoseSource() noexcept;

    // 원본의 component 변환이다.
    Array<Transform3d> SourceNow() noexcept {
        return source.ComponentOf(source.pose.View());
    }

    RandomStream random;
    ReachLog reach;
    ProbeLog seen;
    // IK step 앞의 대상 pose다.
    Array<Transform3d> before;
    Array<IkRigGoal> goals;
    Array<RetargetIkChainSettings> chainSettings;
    Array<IkRetargetStep::GoalStep> goalSteps;
    Array<IkRigTemplate::Solver> solvers;
};

// 손과 발의 사슬이다. AddLimbGoals가 목표를 놓는다.
struct Limb {
    StringView chain;
    StringView start;
    StringView end;
};

inline constexpr Limb Limbs[] = {
    {"arm_l", "clavicle_l", "hand_l"},
    {"arm_r", "clavicle_r", "hand_r"},
    {"leg_l", "thigh_l", "toe_l"},
    {"leg_r", "thigh_r", "toe_r"},
};

} // namespace rocks::retarget_test
