#pragma once

#include "MotionWarpAdvance.h"
#include "MotionWarpNotice.h"
#include "MotionWarpPlayback.h"
#include "MotionWarpTargetEdges.h"
#include "MotionWarpTargetRule.h"
#include "MotionWarpTargetState.h"

#include <AnimationRuntime/Composition/AnimationCompositionBoneScratch.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// MotionWarpingComponent의 실행 상태다. 저장하지 않는다.
struct MotionWarpingState {
    explicit MotionWarpingState(Allocator& allocator) noexcept
        : targets(allocator), rules(allocator), edges(allocator), playbacks(allocator),
          followed(allocator), advance(allocator), boneScratch(allocator), notices(allocator) {
    }

    // MotionWarpingComponent의 목표 목록과 같은 순서다.
    Array<MotionWarpTargetState> targets;
    // 더한 차례다.
    Array<MotionWarpTargetRule> rules;
    MotionWarpTargetEdges edges;
    Array<MotionWarpPlayback> playbacks;
    // 이 컴포넌트보다 먼저 Tick하게 한 컴포넌트다.
    Array<ObjectHandle> followed;
    // 고치는 중인 진행이다. 버퍼를 다시 쓰려고 둔다.
    MotionWarpAdvance advance;
    AnimationCompositionBoneScratch boneScratch;
    Array<MotionWarpNotice> notices;
    // ModifyRootMotion 안이다. 처리기를 부르는 동안에도 참이다.
    bool isModifying = false;
    bool isSendingNotices = false;
};

} // namespace rocks::detail
