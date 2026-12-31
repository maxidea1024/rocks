#pragma once

#include <Core/Math/Quaternion.h>
#include <MotionWarping/MotionWarpTargetMode.h>

namespace rocks::detail {

// 목표 하나에서 게임이 주지 않은 값이다. MotionWarpingComponent의 목표 목록과 같은 순서로 둔다.
struct MotionWarpTargetState {
    // 마지막으로 읽은 World 방향이다. MotionWarpTarget::rotation은 이 값을 각도로 바꾼 것이다.
    Quatd rotation = Quatd::Identity();
    // MotionWarpOffsetSpace::TowardOwner의 축이다. 목표를 줄 때 정한다.
    Quatd ownerAxes = Quatd::Identity();
    // 없는 본이나 소켓이라고 알렸다.
    bool warnedMissingBone = false;
    // 이번 진행에서 규칙이 멈춘 정도다. Warp면 멈추지 않는다.
    MotionWarpTargetMode ruleMode = MotionWarpTargetMode::Warp;
    // 이번 진행에서 규칙이 구간을 껐다. 새로 들어서는 구간도 끈 채로 지난다.
    bool disablesWindows = false;
    // 이번 진행에서 규칙이 따라가기를 멈췄다. 자리가 튄 것으로 보지 않게 이번까지는 따라가는
    // 목표로 계산한다.
    bool hasJustStopped = false;
};

} // namespace rocks::detail
