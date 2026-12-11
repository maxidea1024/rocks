#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <ToolElements/Charts/ChartReducer.h>
#include <ToolElements/Charts/ChartSeries.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Charts/Sparkline.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogSparkline{"UiFramework.Charts"};
// 마지막 값 점 크기·최소·최대 띠 알파다.
constexpr float LastDotSize = 3;
constexpr float RangeBandAlpha = 0.2f;
constexpr float PixelCenter = 0.5f;
// 접근성 요약 문구다(값은 실행 중 값 — 없으면 "-").
constexpr TextLiteral SparklineSummaryText =
    Loc("ToolElements.Sparkline.Summary", "last {Last}, min {Min}, max {Max}",
        {.note = "Screen reader summary of a small line chart; the values are numbers."});
constexpr StringView SparklineMissingValue = "-";

} // namespace

Sparkline::Sparkline(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), line_(allocator), lastText_(allocator),
      minText_(allocator), maxText_(allocator) {
}

Result<void> Sparkline::SetPoints(Span<const ChartPoint> points, uint64 revision) noexcept {
    // 검사는 ChartSeries와 같다(한 곳의 규칙).
    ChartSeries check(allocator_);
    auto valid = check.SetPoints(points, revision);
    if (!valid) {
        return valid;
    }

    points_ = points;
    revision_ = revision;
    dirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    return Result<void>::Success();
}

void Sparkline::SetColor(LinearColor color) noexcept {
    color_ = color;
    InvalidatePaint();
}

void Sparkline::SetShowLast(bool show) noexcept {
    showLast_ = show;
    InvalidatePaint();
}

void Sparkline::SetShowRange(bool show) noexcept {
    showRange_ = show;
    InvalidatePaint();
}

usize Sparkline::ReducedPointCount() const noexcept {
    return line_.points.Size();
}

Vec2 Sparkline::ComputeDesiredSize(float) const noexcept {
    return SparklineDefaultSize;
}

void Sparkline::Rebuild() noexcept {
    dirty_ = false;
    line_.Clear();
    hasLast_ = false;
    lastText_.Clear();
    minText_.Clear();
    maxText_.Clear();
    if (points_.IsEmpty()) {
        return;
    }

    // 자료 범위에 맞춘 축이다(y는 유한한 값의 최소·최대).
    double minY = 0;
    double maxY = 0;
    bool found = false;
    for (const ChartPoint& point : points_) {
        if (!math::IsNaN(point.y)) {
            minY = found ? math::Min(minY, point.y) : point.y;
            maxY = found ? math::Max(maxY, point.y) : point.y;
            found = true;
        }
    }

    const Vec2 size = GetGeometry().size;
    ChartAxis x(ChartAxisKind::Value);
    ChartAxis y(ChartAxisKind::Value);
    x.SetSize(size.x - 1);
    y.SetSize(size.y - 1);
    (void)x.SetDataRange(points_[0].x, points_[points_.Size() - 1].x);
    (void)y.SetDataRange(minY, maxY > minY ? maxY : minY + 1);
    x.Fit();
    y.Fit();
    if (auto reduced = ReduceLine(points_, x, y, line_); !reduced) {
        Log::Warning(LogSparkline, "A sparkline could not be reduced: {Error}",
                     ErrorCodeName(reduced.Error()));
        line_.Clear();
    }

    minY_ = ChartPixelY(y, maxY);
    maxY_ = ChartPixelY(y, minY);
    const ChartPoint& last = points_[points_.Size() - 1];
    if (!math::IsNaN(last.y)) {
        last_ = {static_cast<float>(x.ToPixel(last.x)), ChartPixelY(y, last.y)};
        hasLast_ = true;
    }

    // 접근성 요약 값: 마지막·최소·최대(없으면 "-").
    auto built = math::IsNaN(last.y) ? lastText_.TryAppend(SparklineMissingValue)
                                     : FormatChartValue(last.y, 0, false, lastText_);
    if (built) {
        built = found ? FormatChartValue(minY, 0, false, minText_)
                      : minText_.TryAppend(SparklineMissingValue);
    }

    if (built) {
        built = found ? FormatChartValue(maxY, 0, false, maxText_)
                      : maxText_.TryAppend(SparklineMissingValue);
    }

    if (!built) {
        Log::Warning(LogSparkline, "A sparkline summary could not be built: {Error}",
                     ErrorCodeName(built.Error()));
        lastText_.Clear();
        minText_.Clear();
        maxText_.Clear();
    }
}

Result<void> Sparkline::Arrange(const Geometry& geometry) noexcept {
    const bool resized = !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (dirty_ || resized) {
        Rebuild();
    }

    return Result<void>::Success();
}

Result<void> Sparkline::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Geometry pixel =
        geometry.MakeChild(geometry.size, {1, 0, 0, 1, PixelCenter, PixelCenter}, {}, {});
    Result<void> painted = Result<void>::Success();
    if (showRange_ && !line_.points.IsEmpty()) {
        LinearColor band = color_;
        band.a *= RangeBandAlpha;
        const Vec2 quad[] = {{0, minY_}, {geometry.size.x, minY_}, {geometry.size.x, maxY_},
                             {0, minY_}, {geometry.size.x, maxY_}, {0, maxY_}};
        painted = list.TryAddTriangles(geometry, quad, band, layer);
    }

    for (usize batch = 0; painted && batch < line_.starts.Size(); ++batch) {
        const usize begin = line_.starts[batch];
        const usize end =
            batch + 1 < line_.starts.Size() ? line_.starts[batch + 1] : line_.points.Size();
        painted = list.TryAddLines(pixel, line_.points.View().Slice(begin, end - begin),
                                   {.color = color_, .thickness = 1, .antialias = false}, layer);
    }

    if (painted && showLast_ && hasLast_) {
        const float half = LastDotSize * 0.5f;
        const Vec2 dot[] = {{last_.x - half, last_.y - half}, {last_.x + half, last_.y - half},
                            {last_.x + half, last_.y + half}, {last_.x - half, last_.y - half},
                            {last_.x + half, last_.y + half}, {last_.x - half, last_.y + half}};
        painted = list.TryAddTriangles(geometry, dot, color_, layer);
    }

    if (!painted && warnedRevision_ != revision_ + 1) {
        warnedRevision_ = revision_ + 1;
        Log::Warning(LogSparkline, "A sparkline could not be drawn: {Error}",
                     ErrorCodeName(painted.Error()));
    }

    return Result<void>::Success();
}

AccessibleRole Sparkline::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Text Sparkline::DefaultAccessibleText() const noexcept {
    // 질의 때 서식 Text로 만든다 — 읽는 창의 언어로 풀린다. 자료가 없으면 빈 글자다.
    if (lastText_.IsEmpty()) {
        return Text::FromValue(StringView{});
    }

    return SparklineSummaryText.Format({{"Last", Text::FromValue(lastText_.View())},
                                        {"Min", Text::FromValue(minText_.View())},
                                        {"Max", Text::FromValue(maxText_.View())}});
}

} // namespace rocks::ui
