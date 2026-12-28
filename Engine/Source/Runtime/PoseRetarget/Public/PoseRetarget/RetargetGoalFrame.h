#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetGoal.h>
#include <PoseRetarget/RetargetPelvisMotion.h>

namespace rocks {

// 목표 step이 한 프레임에서 보고 고치는 것이다(Docs/Design/PoseRetarget 4.2절). 고치는 것은
// goals와 missingCurve뿐이다.
struct RetargetGoalFrame {
    // 원본의 본마다의 component 변환이다. 모든 본이 있고 크기는 1이다.
    Span<const Transform3d> source;
    // 대상의 pose다. IK로 옮기기 전의 것이다.
    const IkPose& target;
    const RetargetPelvisMotion& pelvis;
    // RetargetGoalBindContext::GoalBones와 같은 차례다. 켜진 목표의 본과 그 사슬의 시작 본은 이번
    // pose가 계산한다. 꺼진 목표는 건드리지 않는다.
    Span<RetargetGoal> goals;
    // 앞 프레임에서 지난 시간이다(초). 0이면 기억을 바꾸지 않는다.
    double deltaSeconds = 0.0;
    // 원본의 커브와, 앞 프레임의 component 공간에 적은 자리를 이번 공간으로 옮기는 변환이다(2.8절).
    Span<const RetargetCurve> curves = {};
    Transform3d componentMotion = Transform3d::Identity();
    // step이 찾았으나 curves에 없는 첫 커브다. 결과에 적는다.
    Name missingCurve = {};
};

} // namespace rocks
