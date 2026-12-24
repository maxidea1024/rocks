#pragma once

#include <Core/Math/Interval.h>
#include <Core/Text/String.h>
#include <ToolElements/Time/TimeTicks.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// range를 pixels 너비로 보일 때 글자가 겹치지 않는 눈금 간격이다. probe와 scratch로 글자를 재므로
// 그 내용은 바뀐다. 오류: 셰이핑·할당 실패.
Result<TimeTickStep> MeasureTimeTickStep(const TimeFormat& format, const Interval<double>& range,
                                         double pixels, TextShaper& shaper, float fontSize,
                                         TextLabel& probe, String& scratch) noexcept;

} // namespace rocks::ui
