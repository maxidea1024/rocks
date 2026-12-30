#pragma once

#include <AnimationRuntime/ClipBindingWarning.h>

namespace rocks {

// 재생 자료의 클립을 메시와 연결할 때 나온 경고 하나다(BindSharedAnimationClips).
struct SharedAnimationClipWarning {
    // 재생 자료의 clips 번호다.
    uint32 clip = 0;
    ClipBindingWarning warning;
};

} // namespace rocks
