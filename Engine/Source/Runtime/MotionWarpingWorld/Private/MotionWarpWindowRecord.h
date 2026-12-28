#pragma once

#include <Core/Memory/UniquePtr.h>
#include <MotionWarping/MotionWarpEventSettings.h>
#include <MotionWarping/RootMotionScaleEventSettings.h>

namespace rocks::detail {

// 구간 하나에서 계산이 모르는 값이다. MotionWarpPlayback::steps와 같은 순서로 둔다.
struct MotionWarpWindowRecord {
    // 코드로 더한 구간의 설정이다. 에셋의 구간이면 둘 다 비어 있다.
    UniquePtr<MotionWarpEventSettings> warp;
    UniquePtr<RootMotionScaleEventSettings> scale;
    // 이번 진행에서 처음 들어선다. beforeUpdate를 내는 동안에만 참일 수 있다.
    bool isStarting = false;
    // 이번 진행에서 끝에 닿았다.
    bool isReached = false;
    bool warnedHeight = false;
    bool warnedMissingBone = false;
};

} // namespace rocks::detail
