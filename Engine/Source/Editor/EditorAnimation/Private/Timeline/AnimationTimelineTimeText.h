#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Time/FrameRate.h>
#include <Localization/Text.h>
#include <ToolElements/Time/TimeDisplay.h>

namespace rocks::editor {

// 타임라인 항목의 툴팁에 보이는 시간이다(예: "1.50s", "45"). 문제가 있는 항목의 시간은 유한하지
// 않을 수 있다. 그때는 빈 Text다. 까닭은 문제의 글이 따로 알린다.
Text AnimationTimelineTimeText(Allocator& allocator, double seconds, ui::TimeDisplay display,
                               FrameRate rate) noexcept;

} // namespace rocks::editor
