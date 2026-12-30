#pragma once

#include <Base/Types.h>

namespace rocks {

// World 시각이 같은 사건 묶음이다(UE FFrameSpan — Docs/Design/StateTree 14.6절).
struct StateTreeRecordedFrame {
    double worldTime = 0.0;
    // StateTreeTimeline::Events의 번호와 수다.
    uint32 firstEvent = 0;
    uint32 eventCount = 0;
};

} // namespace rocks
