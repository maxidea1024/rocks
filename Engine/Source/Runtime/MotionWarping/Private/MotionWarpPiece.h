#pragma once

#include "MotionWarpFrame.h"

#include <MotionWarping/MotionWarpStep.h>

namespace rocks {

// 구간 하나를 지나는 조각 하나다. 조각은 구간과 회전을 마칠 자리에 걸치지 않는다.
struct MotionWarpPiece {
    const MotionWarpAnimation& animation;
    const MotionWarpFrame& frame;
    // 타임라인 초다. begin < end다.
    float begin = 0.0f;
    float end = 0.0f;
    // 이 조각과, 조각의 시작부터 구간의 끝까지의 애니메이션 이동이다. 다른 구간이 고치기 전이다.
    Transform3f motion;
    Transform3f remaining;
};

// 구간의 끝에서 메시가 있어야 할 자리와, 구간 뒤에 남은 회전이다(Docs/Design/MotionWarping 2.3절).
struct MotionWarpGoal {
    Vec3d location;
    Quatd rotation;
    // arriveAtAnimationEnd일 때 구간이 끝난 뒤 애니메이션이 도는 양이다.
    Quatd turnAfter = Quatd::Identity();
};

MotionWarpGoal FindMotionWarpGoal(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                                  const MotionWarpFrame& frame) noexcept;

// begin부터 구간의 끝까지의 이동을 따라 나눌 수 있는지다(3.3절).
bool FollowsMotion(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                   const MotionWarpFrame& frame, float begin) noexcept;

// 회전을 마칠 타임라인 자리다(3.4절).
float MotionWarpRotationDeadline(const MotionWarpStep& step) noexcept;

// 이 조각의 고친 이동(컴포넌트 공간)과 회전이다.
Vec3 WarpTranslation(const MotionWarpStep& step, const MotionWarpGoal& goal,
                     const MotionWarpPiece& piece) noexcept;
Quat WarpRotation(MotionWarpStep& step, const MotionWarpGoal& goal,
                  const MotionWarpPiece& piece) noexcept;

} // namespace rocks
