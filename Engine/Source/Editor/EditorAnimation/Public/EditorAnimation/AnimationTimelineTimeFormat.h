#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 타임라인이 시간을 보이는 방식이다(UE EFrameNumberDisplayFormats).
ROCKS_ENUM()
enum class AnimationTimelineTimeFormat : uint8 {
    Seconds ROCKS_ENUMERATOR(DisplayName = "Seconds") = 0,
    Frames ROCKS_ENUMERATOR(DisplayName = "Frames") = 1
};

} // namespace rocks::editor
