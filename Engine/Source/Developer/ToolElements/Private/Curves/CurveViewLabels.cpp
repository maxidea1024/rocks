#include "../Charts/PowerOfTen.h"
#include "../Time/TimeTickLayout.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <ToolElements/Editing/LabelPool.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Curves/CurveGridLines.h>
#include <ToolElements/Time/TimeScale.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 곡선 화면의 격자 선과 축·칸 글자다(Docs/Design/UiToolkit 53.12.4–53.12.5절).

namespace rocks::ui {

namespace {

// 값 격자는 높이의 1/5마다다(UE).
constexpr double CurveValueGridDivisions = 5;
// 축 글자와 선·가장자리 사이다.
constexpr float CurveLabelGap = 3;
// 칸의 값 글자 자릿수를 정하는 간격(값 범위의 비율 이하인 10의 거듭제곱)이다.
constexpr double CurveLaneValueStep = 0.1;

} // namespace

Result<void> CurveView::AddLabel(StringView text, ColorRef color, Vec2 at, Vec2 pivot) noexcept {
    return labels_->Add(*shaper_, text, fontSize_, color, at, pivot);
}

Result<void> CurveView::AddValueLabel(double value, double step, Vec2 at, Vec2 pivot) noexcept {
    scratch_.Clear();
    if (auto formatted = FormatChartValue(value, step, false, scratch_); !formatted) {
        return formatted;
    }

    return AddLabel(scratch_.View(), ColorRef::FromTheme(ThemeSlot::Foreground), at, pivot);
}

Result<void> CurveView::BuildLaneLabels() noexcept {
    // 칸마다 이름(왼쪽 위)과 값 범위(오른쪽 위·아래)다. 평평한 곡선은 가운데 값 하나다.
    const float right = space_.Size().x - CurveLabelGap;
    for (const auto& track : tracks_) {
        const Box2<float> lane = LaneOf(*track);
        scratch_.Clear();
        if (auto named = ResolveDisplayText(track->source->Name(), scratch_);
            !named && named.Error() == ErrorCode::OutOfMemory) {
            return named;
        }

        auto shaped = AddLabel(scratch_.View(), ColorRef::Specified(track->source->Color()),
                               {CurveLabelGap, lane.min.y + CurveLabelGap}, {0, 0});
        const Optional<Interval<double>> values = track->source->ValueRange();
        const double step = PowerOfTenAtMost(track->range.Size() * CurveLaneValueStep);
        if (shaped && values && values->Size() > CurveFlatRange) {
            shaped =
                AddValueLabel(track->range.max, step, {right, lane.min.y + CurveLabelGap}, {1, 0});
            if (shaped) {
                shaped = AddValueLabel(track->range.min, step, {right, lane.max.y - CurveLabelGap},
                                       {1, 1});
            }
        } else if (shaped) {
            const float middle = (lane.min.y + lane.max.y) * 0.5f;
            shaped = AddValueLabel(track->range.min + track->range.Size() * 0.5, step,
                                   {right, middle - CurveLabelGap}, {1, 1});
        }

        if (!shaped) {
            return shaped;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveView::RebuildLabels() noexcept {
    const Vec2 size = space_.Size();
    labels_->Begin();
    Result<void> shaped = Result<void>::Success();
    if (mode_ == CurveViewMode::Stacked) {
        valueLines_.Clear();
        // 칸의 격자는 값 범위를 똑같이 나눈 선이다.
        valueGridStep_ = 1.0 / CurveLaneDivisions;
        shaped = BuildLaneLabels();
    } else {
        auto step = BuildCurveGridLines(space_.Value(), static_cast<double>(size.y),
                                        size.y / CurveValueGridDivisions, valueLines_);
        valueGridStep_ = step ? step.Value() / CurveGridMinorDivisions : 0.0;
        shaped = step ? probe_->ShapeValue(*shaper_, "0", fontSize_)
                      : Result<void>::Failure(step.Error());
        // 글자는 선 위에 놓인다. 위쪽 끝에서 잘릴 글자는 내지 않는다.
        const float height = shaped ? probe_->ComputeDesiredSize(1).y : 0;
        for (const CurveGridLine& line : valueLines_) {
            const auto y = static_cast<float>(space_.ValueToPixel(line.value));
            if (shaped && line.major && y >= height) {
                shaped = AddValueLabel(line.value, step.Value(), {CurveLabelGap, y}, {0, 1});
            }
        }
    }

    if (!shaped) {
        return shaped;
    }

    const TimeFormat format = timeScale_ ? timeScale_->Format() : timeFormat_;
    auto step = MeasureTimeTickStep(format, space_.Time(), static_cast<double>(size.x), *shaper_,
                                    fontSize_, *probe_, scratch_);
    shaped = step ? BuildTimeTicks(space_.Time(), step.Value(), timeTicks_)
                  : Result<void>::Failure(step.Error());
    // 왼쪽 아래 구석에서 값의 글자와 겹치거나 오른쪽 끝에서 잘릴 시간 글자는 내지 않는다.
    const usize valueLabels = labels_->Count();
    for (const TimeTick& tick : timeTicks_) {
        if (!shaped || !tick.major) {
            continue;
        }

        scratch_.Clear();
        shaped = FormatTime(format, tick.time, step.Value().major, scratch_);
        if (shaped) {
            const auto x = static_cast<float>(space_.TimeToPixel(tick.time));
            shaped = labels_->AddIfClear(valueLabels, size.x, *shaper_, scratch_.View(), fontSize_,
                                         ColorRef::FromTheme(ThemeSlot::Foreground),
                                         {x + CurveLabelGap, size.y - CurveLabelGap}, {0, 1});
        }
    }

    labels_->End();
    return shaped;
}

} // namespace rocks::ui
