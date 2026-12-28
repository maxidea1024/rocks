#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 구간이 끝난 까닭이다(Docs/Design/MotionWarping 4.3절).
ROCKS_ENUM(ScriptType)
enum class MotionWarpWindowEnd : uint8 {
    // 구간의 끝까지 지났다.
    Reached = 0,
    // 끝에 닿기 전에 구간 밖으로 옮겨 갔다(섹션 이동, 자리 옮기기, 역재생).
    Left = 1,
    // 재생이 끊겼다(정지, 다른 재생, 블렌드 아웃).
    Interrupted = 2,
    // 게임이 껐다.
    Disabled = 3
};

} // namespace rocks
