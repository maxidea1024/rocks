#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 클립의 원본 프레임이다. 한 장 표본의 시간을 프레임 번호로 고칠 때 쓴다(Docs/Design/
// AnimationBlend 10.6.2절).
struct AnimationBlendClipFrames {
    // 초당 프레임 수다. 양수다.
    double rate = 0.0;
    // 마지막 프레임의 번호다.
    int32 last = 0;
    // 클립의 길이(초)다.
    double length = 0.0;
};

} // namespace rocks::editor
