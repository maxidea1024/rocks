#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 시간을 글자로 보이는 방식이다(Docs/Design/UiToolkit 53.12.8절 — UE EFrameNumberDisplayFormats).
enum class TimeDisplay : uint8 {
    // "1.25s"
    Seconds,
    // "30" — 프레임 번호
    Frames,
    // "00:00:01:06" — 시:분:초:프레임. 프레임을 건너뛰지 않는 표기(NDF)다.
    Timecode,
};

} // namespace rocks::ui
