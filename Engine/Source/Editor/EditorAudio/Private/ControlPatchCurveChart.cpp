#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCurveChart.h"

#include "ControlParameterUnit.h"
#include "ControlPatchCurve.h"
#include "EditorAudioLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral DefaultText = Loc("ControlPatchEditor.Default", "Default");
constexpr TextLiteral ValueText = Loc("ControlPatchEditor.Value", "Value");
constexpr usize DefaultSeries = 0;
constexpr usize ValueSeries = 1;
constexpr float CurveThickness = 1.5f;
constexpr float DefaultDash = 6.0f;
constexpr float DefaultOpacity = 0.6f;
constexpr float BypassOpacity = 0.35f;

// 손으로 고친 NaN도 바뀌지 않았으면 같은 값이다(프레임마다 다시 그리지 않는다).
bool SameValue(double left, double right) noexcept {
    return left == right || (math::IsNaN(left) && math::IsNaN(right));
}

bool Same(Span<const ui::ChartPoint> left, Span<const ui::ChartPoint> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at].x != right[at].x || !SameValue(left[at].y, right[at].y)) {
            return false;
        }
    }

    return true;
}

} // namespace

ControlPatchCurveChart::ControlPatchCurveChart(Allocator& allocator) noexcept
    : allocator_(allocator), points_(allocator), next_(allocator), caption_(allocator) {
}

ControlPatchCurveChart::~ControlPatchCurveChart() noexcept {
    // 창이 차트를 더 오래 쥘 수 있다.
    Withdraw();
}

void ControlPatchCurveChart::Withdraw() noexcept {
    if (!chart_) {
        return;
    }

    chart_->SetXReadoutFormat({});
    for (usize at = 0; at < chart_->SeriesCount(); ++at) {
        chart_->Series(at)->readoutFormat = {};
        (void)chart_->SetSeriesPoints(at, {}, ++revision_);
    }
}

Result<void> ControlPatchCurveChart::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (chart_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = SharedPtr<ui::XYChart>::TryMake(allocator_, allocator_, shaper);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::XYChart& chart = *made.Value();
    if (auto ready = chart.Initialize({.xKind = ui::ChartAxisKind::Value, .showLegend = false});
        !ready) {
        return ready;
    }

    defaultColor_ = ui::DefaultThemeColors().Get(ui::ThemeSlot::Foreground);
    defaultColor_.a *= DefaultOpacity;
    auto line = chart.AddSeries(Text(DefaultText), ui::ChartSeriesKind::Line, defaultColor_);
    auto curve = line ? chart.AddSeries(Text(ValueText), ui::ChartSeriesKind::Line,
                                        ui::DefaultThemeColors().Get(ui::ThemeSlot::AccentBlue))
                      : Result<usize>::Failure(line.Error());
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    ui::ChartSeries& defaults = *chart.Series(DefaultSeries);
    defaults.dashLength = DefaultDash;
    defaults.antialias = true;
    ui::ChartSeries& values = *chart.Series(ValueSeries);
    values.thickness = CurveThickness;
    values.antialias = true;
    color_ = values.color;

    const auto output = [this](double value, String& out) noexcept {
        return AppendControlValue(caption_.Output(), value, out);
    };
    defaults.readoutFormat = ui::ChartValueFormat::CreateLambda(output);
    values.readoutFormat = ui::ChartValueFormat::CreateLambda(output);
    chart.SetXReadoutFormat(
        ui::ChartValueFormat::CreateLambda([this](double value, String& out) noexcept {
            return AppendControlValue(caption_.Input(), value, out);
        }));
    chart_ = Move(made.Value());
    return Result<void>::Success();
}

void ControlPatchCurveChart::Show(const ControlPatchInputState& state) noexcept {
    if (!chart_) {
        return;
    }

    if (auto updated = Update(state); updated) {
        failureNoted_ = false;
        return;
    } else if (!failureNoted_) {
        failureNoted_ = true;
        Log::Error(LogEditorAudio,
                   "The curve of a control patch input could not be drawn ({Error})",
                   ErrorCodeName(updated.Error()));
    }
}

TextLiteral ControlPatchCurveChart::ProblemText(ControlPatchProblem problem) noexcept {
    switch (problem) {
    case ControlPatchProblem::ParameterMissing:
        return Loc("ControlPatchEditor.ParameterProblem", "No curve: a parameter was not found");
    case ControlPatchProblem::ParameterOutOfRange:
        return Loc("ControlPatchEditor.ParameterRangeProblem",
                   "No curve: a setting of a parameter is out of range");
    case ControlPatchProblem::CurveMissing:
        return Loc("ControlPatchEditor.CurveProblem", "No curve: the external curve was not found");
    case ControlPatchProblem::ScalarOutOfRange:
        return Loc("ControlPatchEditor.ScalarProblem",
                   "No curve: the exponential scalar is out of range");
    case ControlPatchProblem::None:
    case ControlPatchProblem::NoValue:
        break;
    }

    return Loc("ControlPatchEditor.ValueProblem", "No curve: every value is not a finite number");
}

Result<ControlPatchProblem>
ControlPatchCurveChart::Build(const ControlPatchInputState& state) noexcept {
    using Built = Result<ControlPatchProblem>;
    next_.Clear();
    if (const ControlPatchProblem problem = FindControlPatchProblem(state);
        problem != ControlPatchProblem::None) {
        return Built::Success(problem);
    }

    if (auto built = BuildControlPatchCurve(state.kind, state.scalar, state.custom, next_);
        !built) {
        return built.Error() == ErrorCode::InvalidArgument
                   ? Built::Success(ControlPatchProblem::ScalarOutOfRange)
                   : Built::Failure(built.Error());
    }

    for (const ui::ChartPoint& point : next_) {
        if (!math::IsNaN(point.y)) {
            return Built::Success(ControlPatchProblem::None);
        }
    }

    next_.Clear();
    return Built::Success(ControlPatchProblem::NoValue);
}

Result<void> ControlPatchCurveChart::Update(const ControlPatchInputState& state) noexcept {
    auto problem = Build(state);
    if (!problem) {
        return Result<void>::Failure(problem.Error());
    }

    if (auto titled = SetTitle(state); !titled) {
        return titled;
    }

    const float defaultValue = state.output.values.defaultNormalized;
    const bool clamps = state.output.values.clampToNormalizedRange;
    if (shown_ && problem_ == problem.Value() && bypass_ == state.bypass && clamps_ == clamps &&
        SameValue(default_[0].y, defaultValue) && Same(points_.View(), next_.View())) {
        return Result<void>::Success();
    }

    shown_ = false;
    if (problem.Value() != ControlPatchProblem::None) {
        if (auto told = chart_->SetNoDataText(Text(ProblemText(problem.Value()))); !told) {
            return told;
        }
    }

    if (auto set = SetPoints(state.bypass, defaultValue); !set) {
        return set;
    }

    if (auto ranged = SetRange(clamps); !ranged) {
        return ranged;
    }

    problem_ = problem.Value();
    bypass_ = state.bypass;
    clamps_ = clamps;
    shown_ = true;
    return Result<void>::Success();
}

Result<void> ControlPatchCurveChart::SetTitle(const ControlPatchInputState& state) noexcept {
    auto changed = caption_.Update(state);
    if (!changed || !changed.Value()) {
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    }

    auto set = chart_->SetTitle(ControlPatchTitle(state));
    if (!set) {
        caption_.Forget();
    }

    return set;
}

Result<void> ControlPatchCurveChart::SetPoints(bool bypass, float defaultValue) noexcept {
    LinearColor color = color_;
    LinearColor defaultColor = defaultColor_;
    color.a *= bypass ? BypassOpacity : 1.0f;
    defaultColor.a *= bypass ? BypassOpacity : 1.0f;
    chart_->Series(ValueSeries)->color = color;
    chart_->Series(DefaultSeries)->color = defaultColor;

    // 앞 점은 차트가 새 점을 받을 때까지 next_에 살아 있다.
    Array<ui::ChartPoint> before = Move(points_);
    points_ = Move(next_);
    next_ = Move(before);
    default_[0].y = defaultValue;
    default_[1].y = defaultValue;
    const Span<const ui::ChartPoint> line =
        points_.IsEmpty() ? Span<const ui::ChartPoint>() : Span<const ui::ChartPoint>(default_);
    auto set = chart_->SetSeriesPoints(ValueSeries, points_.View(), ++revision_);
    if (set) {
        set = chart_->SetSeriesPoints(DefaultSeries, line, ++revision_);
    }

    if (!set) {
        // 차트가 앞 점을 가리키지 않게 비운다.
        (void)chart_->SetSeriesPoints(ValueSeries, {}, ++revision_);
        (void)chart_->SetSeriesPoints(DefaultSeries, {}, ++revision_);
        points_.Clear();
    }

    return set;
}

Result<void> ControlPatchCurveChart::SetRange(bool clamps) noexcept {
    if (points_.IsEmpty()) {
        return Result<void>::Success();
    }

    double bottom = 0.0;
    double top = 1.0;
    if (!clamps) {
        bottom = math::Min(bottom, default_[0].y);
        top = math::Max(top, default_[0].y);
        for (const ui::ChartPoint& point : points_) {
            if (!math::IsNaN(point.y)) {
                bottom = math::Min(bottom, point.y);
                top = math::Max(top, point.y);
            }
        }
    }

    if (bottom == bottom_ && top == top_) {
        return Result<void>::Success();
    }

    const double margin = (top - bottom) * ui::XYChartAutoPadding;
    if (auto ranged = chart_->SetYRange(bottom - margin, top + margin); !ranged) {
        return ranged;
    }

    bottom_ = bottom;
    top_ = top;
    chart_->Fit();
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
