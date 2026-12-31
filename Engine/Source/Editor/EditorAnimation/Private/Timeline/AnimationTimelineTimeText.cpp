#include "AnimationTimelineTimeText.h"

#include <Core/Text/String.h>
#include <ToolElements/Time/TimeFormat.h>

namespace rocks::editor {

namespace animation_timeline_time_text {

// 초를 보일 때 구별하는 가장 짧은 시간이다.
constexpr double Resolution = 0.01;

} // namespace animation_timeline_time_text

Text AnimationTimelineTimeText(Allocator& allocator, double seconds, ui::TimeDisplay display,
                               FrameRate rate) noexcept {
    String text(allocator);
    const ui::TimeFormat format{.display = display, .rate = rate};
    (void)ui::FormatTime(format, seconds, animation_timeline_time_text::Resolution, text);
    return Text::FromValue(text.View());
}

} // namespace rocks::editor
