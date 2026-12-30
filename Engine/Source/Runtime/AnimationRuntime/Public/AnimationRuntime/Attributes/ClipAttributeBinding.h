#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시에 묶은 클립 속성 하나다(Docs/Design/AnimationRuntime 10.2절).
struct ClipAttributeBinding {
    // ClipPlayback::attributes의 번호다.
    uint32 attribute = 0;
    // 메시의 본 번호다. 가상 본도 된다.
    uint16 bone = 0;
};

} // namespace rocks
