#include "TimeTickLayout.h"

#include <Core/Math/MathUtility.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 첫 어림에서 화면 하나에 놓는다고 보는 큰 눈금 수다.
constexpr double FirstGuessTicks = 10;

} // namespace

Result<TimeTickStep> MeasureTimeTickStep(const TimeFormat& format, const Interval<double>& range,
                                         double pixels, TextShaper& shaper, float fontSize,
                                         TextLabel& probe, String& scratch) noexcept {
    using Found = Result<TimeTickStep>;
    if (!(pixels > 0) || range.Size() <= 0) {
        return Found::Success({});
    }

    // 간격이 소수 자리를 정하고 소수 자리가 글자 너비를, 너비가 간격을 정한다. 어림한 간격으로 한
    // 번 고른 뒤 그 간격의 글자로 다시 고른다.
    TimeTickStep step{range.Size() / FirstGuessTicks};
    for (int32 pass = 0; pass < 2; ++pass) {
        double width = 0;
        const double ends[] = {range.min, range.max};
        for (const double end : ends) {
            scratch.Clear();
            auto shaped = FormatTime(format, end, step.major, scratch);
            if (shaped) {
                shaped = probe.ShapeValue(shaper, scratch.View(), fontSize);
            }

            if (!shaped) {
                return Found::Failure(shaped.Error());
            }

            width = math::Max(width, static_cast<double>(probe.ComputeDesiredSize(1).x));
        }

        step = FindTimeTickStep(format, pixels / range.Size(), width);
    }

    return Found::Success(step);
}

} // namespace rocks::ui
