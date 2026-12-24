#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlGeneratorPreview.h"

#include "ControlGeneratorCurve.h"
#include "EditorAudioLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/XYChart.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral TitleText = Loc("ControlGeneratorEditor.Output", "Output");
constexpr TextLiteral ValueText = Loc("ControlGeneratorEditor.Value", "Value");
constexpr TextLiteral OutOfRangeText =
    Loc("ControlGeneratorEditor.OutOfRange", "No output: a setting is out of range");
constexpr TextLiteral NoLengthText =
    Loc("ControlGeneratorEditor.NoLength", "No output: a looping envelope needs an attack or decay "
                                           "time above 0");
constexpr float CurveThickness = 1.5f;
constexpr float BypassOpacity = 0.35f;
// 생성기의 보통 범위는 0에서 1이다.
constexpr double UsualTop = 1.0;

} // namespace

ControlGeneratorPreview::ControlGeneratorPreview(Allocator& allocator) noexcept
    : allocator_(allocator), points_(allocator) {
}

ControlGeneratorPreview::~ControlGeneratorPreview() noexcept {
    // 창이 차트를 더 오래 쥘 수 있다. 빌려 준 점을 거둔다.
    if (chart_ && chart_->SeriesCount() > 0) {
        (void)chart_->SetSeriesPoints(0, {}, ++revision_);
    }
}

Result<void> ControlGeneratorPreview::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (chart_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = SharedPtr<ui::XYChart>::TryMake(allocator_, allocator_, shaper);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::XYChart& chart = *made.Value();
    if (auto ready = chart.Initialize({.xKind = ui::ChartAxisKind::Time,
                                       .title = Text(TitleText),
                                       .showLegend = false,
                                       .roundTimeTicks = true});
        !ready) {
        return ready;
    }

    if (auto added = chart.AddSeries(Text(ValueText), ui::ChartSeriesKind::Line); !added) {
        return Result<void>::Failure(added.Error());
    }

    ui::ChartSeries& series = *chart.Series(0);
    series.thickness = CurveThickness;
    series.antialias = true;
    color_ = series.color;
    chart_ = Move(made.Value());
    return Result<void>::Success();
}

void ControlGeneratorPreview::Show(const audio::ControlLfoSettings& settings, uint64 key,
                                   bool bypass) noexcept {
    ShowChanged(settings, bypass, lfo_, OutOfRangeText, [&](Array<ui::ChartPoint>& out) noexcept {
        return BuildControlCurve(settings, key, bypass, out);
    });
}

void ControlGeneratorPreview::Show(const audio::ControlAdSettings& settings, bool bypass) noexcept {
    const bool noLength =
        settings.looping && settings.attackSeconds == 0.0f && settings.decaySeconds == 0.0f;
    ShowChanged(settings, bypass, ad_, noLength ? NoLengthText : OutOfRangeText,
                [&](Array<ui::ChartPoint>& out) noexcept {
                    return BuildControlCurve(settings, bypass, out);
                });
}

template <class Settings, class Build>
void ControlGeneratorPreview::ShowChanged(const Settings& settings, bool bypass,
                                          Optional<Settings>& shown, TextLiteral invalidText,
                                          const Build& build) noexcept {
    if (!chart_ || (shown && *shown == settings && bypass_ == bypass)) {
        return;
    }

    Array<ui::ChartPoint> points(allocator_);
    auto built = build(points);
    if (!built && built.Error() == ErrorCode::InvalidArgument) {
        built = chart_->SetNoDataText(Text(invalidText));
    }

    if (built) {
        points_ = Move(points);
        built = Apply(bypass);
    }

    if (built) {
        shown = settings;
        bypass_ = bypass;
        failureNoted_ = false;
        return;
    }

    if (!failureNoted_) {
        failureNoted_ = true;
        Log::Error(LogEditorAudio, "The output of the generator could not be drawn ({Error})",
                   ErrorCodeName(built.Error()));
    }
}

Result<void> ControlGeneratorPreview::Apply(bool bypass) noexcept {
    LinearColor color = color_;
    color.a *= bypass ? BypassOpacity : 1.0f;
    chart_->Series(0)->color = color;
    if (auto set = chart_->SetSeriesPoints(0, points_.View(), ++revision_); !set) {
        // 차트가 앞 점을 가리키지 않게 비운다.
        (void)chart_->SetSeriesPoints(0, {}, ++revision_);
        points_.Clear();
        return set;
    }

    if (points_.IsEmpty()) {
        return Result<void>::Success();
    }

    const double seconds = points_[points_.Size() - 1].x;
    double top = UsualTop;
    for (const ui::ChartPoint& point : points_) {
        top = math::Max(top, point.y);
    }

    if (seconds == seconds_ && top == top_) {
        return Result<void>::Success();
    }

    seconds_ = seconds;
    top_ = top;
    const double margin = top * ui::XYChartAutoPadding;
    if (auto ranged = chart_->SetYRange(-margin, top + margin); !ranged) {
        return ranged;
    }

    chart_->Fit();
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
