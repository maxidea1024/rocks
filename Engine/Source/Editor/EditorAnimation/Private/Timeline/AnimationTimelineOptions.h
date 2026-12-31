#pragma once

#include "AnimationTimingOptions.h"

#include <ToolElements/Time/TimeDisplay.h>

namespace rocks::editor {

// 타임라인의 Options 메뉴로 고른 것이다(Docs/Design/AnimationComposition 13.14.5절).
struct AnimationTimelineOptions {
    ui::TimeDisplay display = ui::TimeDisplay::Frames;
    bool snapsToFrames = false;
    bool snapsToSections = true;
    bool snapsToSegments = true;
    bool snapsToEvents = false;
    // 커브 줄의 그림에 키도 그린다.
    bool showsCurveKeys = false;
    AnimationTimingOptions timing{};

    bool operator==(const AnimationTimelineOptions&) const noexcept = default;
};

} // namespace rocks::editor
