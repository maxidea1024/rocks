#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Curves/CurveGridLines.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 곡선 화면의 격자 선과 축·칸 글자다(Docs/Design/UiToolkit 53.12.4–53.12.5절).

namespace rocks::ui {

namespace {

// 값 격자는 높이의 1/5마다(UE), 시간 격자는 글자가 겹치지 않는 간격이다.
constexpr double CurveValueGridDivisions = 5;
constexpr double CurveTimeGridSpacing = 100;
// 축 글자와 선·가장자리 사이다.
constexpr float CurveLabelGap = 3;
// 칸의 값 글자 자릿수를 정하는 간격(값 범위의 비율)이다.
constexpr double CurveLaneValueStep = 0.1;

} // namespace

Result<void> CurveView::ShapeLabel(usize index, StringView text, ColorRef color, Vec2 at,
                                   Vec2 pivot) noexcept {
    if (index == labels_.Size()) {
        auto made = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = labels_.TryPushBack({made.Value()}); !added) {
            return added;
        }
    }

    AxisLabel& label = labels_[index];
    label.at = at;
    label.pivot = pivot;
    label.label->SetColor(color);
    return label.label->ShapeValue(*shaper_, text, fontSize_);
}

Result<void> CurveView::ShapeValueLabel(usize index, double value, double step, Vec2 at,
                                        Vec2 pivot) noexcept {
    scratch_.Clear();
    if (auto formatted = FormatChartValue(value, step, false, scratch_); !formatted) {
        return formatted;
    }

    return ShapeLabel(index, scratch_.View(), ColorRef::FromTheme(ThemeSlot::Foreground), at,
                      pivot);
}

Result<void> CurveView::BuildLaneLabels(usize& used) noexcept {
    // 칸마다 이름(왼쪽 위)과 값 범위(오른쪽 위·아래)다. 평평한 곡선은 가운데 값 하나다.
    const float right = space_.Size().x - CurveLabelGap;
    for (const auto& track : tracks_) {
        const Box2<float> lane = LaneOf(*track);
        scratch_.Clear();
        if (auto named = ResolveDisplayText(track->source->Name(), scratch_);
            !named && named.Error() == ErrorCode::OutOfMemory) {
            return named;
        }

        auto shaped =
            ShapeLabel(used++, scratch_.View(), ColorRef::Specified(track->source->Color()),
                       {CurveLabelGap, lane.min.y + CurveLabelGap}, {0, 0});
        const Optional<Interval<double>> values = track->source->ValueRange();
        const double step = track->range.Size() * CurveLaneValueStep;
        if (shaped && values && values->Size() > CurveFlatRange) {
            shaped = ShapeValueLabel(used++, track->range.max, step,
                                     {right, lane.min.y + CurveLabelGap}, {1, 0});
            if (shaped) {
                shaped = ShapeValueLabel(used++, track->range.min, step,
                                         {right, lane.max.y - CurveLabelGap}, {1, 1});
            }
        } else if (shaped) {
            const float middle = (lane.min.y + lane.max.y) * 0.5f;
            shaped = ShapeValueLabel(used++, track->range.min + track->range.Size() * 0.5, step,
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
    usize used = 0;
    Result<void> shaped = Result<void>::Success();
    if (mode_ == CurveViewMode::Stacked) {
        valueLines_.Clear();
        shaped = BuildLaneLabels(used);
    } else {
        auto step = BuildCurveGridLines(space_.Value(), static_cast<double>(size.y),
                                        size.y / CurveValueGridDivisions, valueLines_);
        shaped = step ? Result<void>::Success() : Result<void>::Failure(step.Error());
        for (const CurveGridLine& line : valueLines_) {
            if (shaped && line.major) {
                const auto y = static_cast<float>(space_.ValueToPixel(line.value));
                shaped =
                    ShapeValueLabel(used++, line.value, step.Value(), {CurveLabelGap, y}, {0, 1});
            }
        }
    }

    if (!shaped) {
        return shaped;
    }

    auto step = BuildCurveGridLines(space_.Time(), static_cast<double>(size.x),
                                    CurveTimeGridSpacing, timeLines_);
    shaped = step ? Result<void>::Success() : Result<void>::Failure(step.Error());
    for (const CurveGridLine& line : timeLines_) {
        if (shaped && line.major) {
            const auto x = static_cast<float>(space_.TimeToPixel(line.value));
            shaped = ShapeValueLabel(used++, line.value, step.Value(),
                                     {x + CurveLabelGap, size.y - CurveLabelGap}, {0, 1});
        }
    }

    while (labels_.Size() > used) {
        (void)labels_.TryRemoveAt(labels_.Size() - 1);
    }

    return shaped;
}

} // namespace rocks::ui
