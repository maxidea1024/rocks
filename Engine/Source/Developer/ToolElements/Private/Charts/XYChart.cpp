#include "ChartLegendItem.h"
#include "ChartOverlay.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <ToolElements/Charts/ChartReducer.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogXYChart{"UiFramework.Charts"};
// 시리즈 기본 색 순서(테마 Accent)다.
constexpr ThemeSlot SeriesSlots[] = {ThemeSlot::AccentBlue,   ThemeSlot::AccentGreen,
                                     ThemeSlot::AccentOrange, ThemeSlot::AccentPurple,
                                     ThemeSlot::AccentPink,   ThemeSlot::AccentYellow,
                                     ThemeSlot::AccentRed,    ThemeSlot::AccentBrown};
// 영역 채움 알파·축 글자와 축 사이 간격·범례 항목 간격(px)이다.
constexpr float AreaFillAlpha = 0.35f;
constexpr float GridThickness = 1;

Brush Solid() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

// 사각형 하나를 삼각형 둘로 붙인다.
Result<void> AppendQuad(Array<Vec2>& out, Vec2 min, Vec2 max) noexcept {
    const Vec2 quad[] = {min, {max.x, min.y}, max, min, max, {min.x, max.y}};
    return out.TryAppend(Span<const Vec2>(quad));
}

// 글자를 붙이는 눈금이다: 큰 눈금 중 그림 영역 [0, size] 안(TimeTicks는 오른쪽 밖 W + 100까지
// 낸다 — UE도 X < Width만 그린다).
bool HasTickLabel(const ChartTick& tick, float size) noexcept {
    return tick.major && tick.pixel >= 0 && tick.pixel <= size;
}

// 이름을 풀지 못한 오류 중 멈출 것이다(할당 실패·무효 Text). 나머지 해석 실패는
// ResolveDisplayText가 Error로 남기고 원문 패턴을 담아 그대로 보인다.
bool IsChartNameResolveFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::InvalidArgument;
}

// 고정 y 범위로 쓸 수 있는지다(둘 다 비면 자동).
bool IsValidYRange(const Optional<double>& min, const Optional<double>& max) noexcept {
    if (!min && !max) {
        return true;
    }

    return min && max && math::IsFinite(*min) && math::IsFinite(*max) && *min < *max;
}

} // namespace

// 시리즈 하나와 그 줄인 그림이다.
struct XYChart::SeriesState {
    explicit SeriesState(Allocator& allocator) noexcept
        : series(allocator), shownName(allocator), line(allocator), dots(allocator),
          bars(allocator), triangles(allocator) {
    }

    ChartSeries series;
    // 보이는 이름과 붙은 창의 문맥으로 푼 글자(판독·요약)다.
    Text name;
    String shownName;
    ChartPolyline line;
    Array<Vec2> dots;
    Array<ChartBar> bars;
    // 영역·막대·점은 삼각형으로 그린다.
    Array<Vec2> triangles;
    SharedPtr<ChartLegendItem> legend;
    // 그리기 실패를 경고한 revision이다(revision마다 한 번).
    mutable uint64 warnedRevision = 0;
};

XYChart::XYChart(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), series_(allocator),
      xTicks_(allocator), yTicks_(allocator), xLabels_(allocator), yLabels_(allocator),
      titleShown_(allocator), summary_(allocator), scratch_(allocator) {
    // 축 글자·판독 판이 위젯 밖으로 나가지 않게 자른다(UE EWidgetClipping::ClipToBounds).
    SetClipToBounds(true);
}

XYChart::~XYChart() noexcept = default;

Result<SharedPtr<TextLabel>> XYChart::MakeValueLabel(StringView text) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return label;
    }

    auto shaped = ShapeValueLabel(*label.Value(), text);
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    return label;
}

Result<void> XYChart::ShapeValueLabel(TextLabel& label, StringView text) noexcept {
    return label.ShapeValue(*shaper_, text, fontSize_);
}

Result<void> XYChart::ResolveName(const Text& text, String& shown, bool& changed) noexcept {
    String resolved(allocator_);
    if (text.IsValid()) {
        if (auto done = ResolveDisplayText(text, resolved);
            !done && IsChartNameResolveFailure(done.Error())) {
            return done;
        }
    }

    if (resolved.View() != shown.View()) {
        shown = Move(resolved);
        changed = true;
    }

    return Result<void>::Success();
}

Result<void> XYChart::ResolveNames(bool& changed) noexcept {
    auto resolved = ResolveName(titleText_, titleShown_, changed);
    for (usize i = 0; resolved && i < series_.Size(); ++i) {
        resolved = ResolveName(series_[i]->name, series_[i]->shownName, changed);
    }

    return resolved;
}

Result<void> XYChart::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0 ||
        !IsValidYRange(args.yMin, args.yMax)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    x_ = ChartAxis(args.xKind);
    fixedYMin_ = args.yMin;
    fixedYMax_ = args.yMax;
    showLegend_ = args.showLegend;
    roundTimeTicks_ = args.roundTimeTicks;
    titleText_ = args.title.Clone();
    bool titleChanged = false;
    if (auto named = ResolveName(titleText_, titleShown_, titleChanged); !named) {
        return named;
    }

    auto title = MakePlainLabel(allocator_, shaper_, BlankIfEmpty(args.title), fontSize_);
    auto empty = MakePlainLabel(allocator_, shaper_, XYChartNoDataText, fontSize_);
    auto overlay = SharedPtr<ChartOverlay>::TryMake(allocator_, allocator_);
    auto readout = MakeValueLabel({});
    if (!title || !empty || !overlay || !readout) {
        return Result<void>::Failure(!title     ? title.Error()
                                     : !empty   ? empty.Error()
                                     : !overlay ? overlay.Error()
                                                : readout.Error());
    }

    // 제목·빈 자료 글자는 누름·hover를 받지 않는다(그림 영역 입력을 가리지 않게 — 전과 같음).
    title.Value()->SetVisibility(Visibility::HitTestInvisible);
    empty.Value()->SetVisibility(Visibility::HitTestInvisible);

    auto added = overlay.Value()->Initialize(readout.Value());
    if (added) {
        added = TryAddChild(title.Value());
    }

    if (added) {
        added = TryAddChild(empty.Value());
    }

    if (added) {
        added = TryAddChild(overlay.Value());
    }

    if (!added) {
        return added;
    }

    title_ = title.Value();
    empty_ = empty.Value();
    overlay_ = overlay.Value();
    initialized_ = true;
    UpdateSummary();
    return Result<void>::Success();
}

Result<usize> XYChart::AddSeries(const Text& name, ChartSeriesKind kind,
                                 Optional<LinearColor> color) noexcept {
    if (!initialized_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    if (name.IsEmpty()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    auto state = UniquePtr<SeriesState>::TryMake(allocator_, allocator_);
    auto legend = SharedPtr<ChartLegendItem>::TryMake(allocator_, allocator_);
    auto label = MakePlainLabel(allocator_, shaper_, name, fontSize_);
    if (!state || !legend || !label) {
        return Result<usize>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    const usize index = series_.Size();
    SeriesState& added = *state.Value();
    added.series.kind = kind;
    added.series.color =
        color ? *color
              : DefaultThemeColors().Get(
                    SeriesSlots[index % (sizeof(SeriesSlots) / sizeof(SeriesSlots[0]))]);
    added.name = name.Clone();
    bool nameChanged = false;
    auto named = ResolveName(added.name, added.shownName, nameChanged);
    if (named) {
        named = added.series.SetName(name.SourcePattern());
    }

    if (named) {
        named = legend.Value()->Initialize(
            label.Value(), added.series.color, added.series.dashLength >= LineMinDashLength,
            Delegate<void()>::CreateLambda([this, index]() noexcept {
                (void)SetSeriesVisible(index, !IsSeriesVisible(index));
            }));
    }

    if (!showLegend_) {
        legend.Value()->SetVisibility(Visibility::Collapsed);
    }

    // 오버레이가 맨 위에 남도록 범례는 오버레이 앞에 끼운다.
    if (named) {
        named = TryInsertChild(ChildCount() - 1, legend.Value());
    }

    if (named) {
        named = series_.TryPushBack(Move(state.Value()));
        if (!named) {
            (void)RemoveChild(*legend.Value());
        }
    }

    if (!named) {
        return Result<usize>::Failure(named.Error());
    }

    added.legend = legend.Value();
    ViewChanged(false);
    UpdateSummary();
    return Result<usize>::Success(index);
}

usize XYChart::SeriesCount() const noexcept {
    return series_.Size();
}

ChartSeries* XYChart::Series(usize index) noexcept {
    return index < series_.Size() ? &series_[index]->series : nullptr;
}

Result<void> XYChart::SetSeriesPoints(usize index, Span<const ChartPoint> points,
                                      uint64 revision) noexcept {
    if (index >= series_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto set = series_[index]->series.SetPoints(points, revision);
    if (!set) {
        return set;
    }

    UpdateDataRange();
    // 첫 자료는 전체 맞춤이다 — 축 크기를 아는 첫 배치에서 한다.
    if (!fitted_ && !points.IsEmpty()) {
        fitted_ = true;
        fitPending_ = true;
    }

    ViewChanged(false);
    UpdateSummary();
    return Result<void>::Success();
}

Result<void> XYChart::SetSeriesVisible(usize index, bool visible) noexcept {
    if (index >= series_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SeriesState& state = *series_[index];
    state.series.visible = visible;
    state.legend->SetShown(visible);
    ViewChanged(false);
    UpdateReadout();
    UpdateSummary();
    return Result<void>::Success();
}

bool XYChart::IsSeriesVisible(usize index) const noexcept {
    return index < series_.Size() && series_[index]->series.visible;
}

void XYChart::Refresh() noexcept {
    ViewChanged(false);
}

void XYChart::Fit() noexcept {
    x_.Fit();
    followY_ = true;
    ViewChanged(false);
}

Result<void> XYChart::SetYRange(Optional<double> min, Optional<double> max) noexcept {
    if (!IsValidYRange(min, max)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fixedYMin_ = min;
    fixedYMax_ = max;
    followY_ = true;
    ViewChanged(false);
    return Result<void>::Success();
}

Result<void> XYChart::SetTitle(const Text& title) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 실패하면 라벨과 요약이 모두 앞의 제목이다.
    String shown(allocator_);
    bool changed = false;
    if (auto named = ResolveName(title, shown, changed); !named) {
        return named;
    }

    if (auto bound = BindPlainLabel(*title_, shaper_, BlankIfEmpty(title), fontSize_); !bound) {
        return bound;
    }

    titleText_ = title.Clone();
    titleShown_ = Move(shown);
    ViewChanged(false);
    return Result<void>::Success();
}

void XYChart::SetXReadoutFormat(ChartValueFormat&& format) noexcept {
    xReadoutFormat_ = Move(format);
    ViewChanged(false);
}

Result<void> XYChart::SetNoDataText(const Text& text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto bound = BindPlainLabel(*empty_, shaper_, text, fontSize_);
    if (bound) {
        InvalidateArrangement();
    }

    return bound;
}

const TextLabel* XYChart::NoDataLabel() const noexcept {
    return empty_ && empty_->GetVisibility() != Visibility::Collapsed ? empty_.Get() : nullptr;
}

const ChartAxis& XYChart::XAxis() const noexcept {
    return x_;
}

ChartAxis& XYChart::XAxis() noexcept {
    return x_;
}

const ChartAxis& XYChart::YAxis() const noexcept {
    return y_;
}

Optional<double> XYChart::ReadoutX() const noexcept {
    return readoutX_;
}

void XYChart::SetReadoutX(Optional<double> x) noexcept {
    readoutX_ = x;
    UpdateReadout();
    UpdateSummary();
}

void XYChart::ApplyStyles(const UiHostServices& host) noexcept {
    // 바깥 칸이 바뀌면 축 크기·눈금·글자를 다시 계산한다. 다른 칸(축 글자 간격·범례)은 Arrange가
    // 읽는다.
    const ChartStyle* style = host.FindStyle<ChartStyle>(ChartStyleName);
    const ChartStyle& next = style ? *style : DefaultChartStyle();
    if (!(next == style_)) {
        viewDirty_ = viewDirty_ || next.plotMargin != style_.plotMargin;
        style_ = next;
        InvalidateLayout();
        InvalidatePaint();
    }
}

void XYChart::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_) {
        return;
    }

    // 제목·범례 레이블은 트리 안이라 스스로 다시 푼다. 판독 줄·요약에 넣은 이름은 차트가 다시
    // 푼다.
    bool changed = false;
    if (auto resolved = ResolveNames(changed); !resolved) {
        Log::Error(LogXYChart, "The chart could not resolve its title and series names: {Error}",
                   ErrorCodeName(resolved.Error()));
    }

    // 값 레이블(눈금·판독)은 묶지 않았다 — 글꼴 언어가 바뀌었을 수 있고 이름이 바뀌었을 수 있으므로
    // 다음 배치에서 다시 짓는다(Rebuild가 눈금과 판독을 새 이름·글리프로 만든다). ShapeValue가 같은
    // 글자·셰이퍼 세대면 건너뛴다(9.3절 LZ3f4).
    viewDirty_ = true;
    InvalidateArrangement();
    if (changed) {
        UpdateSummary();
    }
}

Box2<float> XYChart::PlotBounds() const noexcept {
    const Vec2 size = GetGeometry().size;
    const Vec4& margin = style_.plotMargin;
    return {{margin.x, margin.y},
            {math::Max(margin.x, size.x - margin.z), math::Max(margin.y, size.y - margin.w)}};
}

const TextLabel* XYChart::YTickLabel(usize index) const noexcept {
    return index < yLabels_.Size() ? yLabels_[index].Get() : nullptr;
}

Element* XYChart::LegendItem(usize index) const noexcept {
    return index < series_.Size() ? series_[index]->legend.Get() : nullptr;
}

usize XYChart::ReducedPointCount(usize index) const noexcept {
    if (index >= series_.Size()) {
        return 0;
    }

    const SeriesState& state = *series_[index];
    return state.line.points.Size() + state.dots.Size() + state.bars.Size();
}

void XYChart::UpdateDataRange() noexcept {
    double min = 0;
    double max = 0;
    bool found = false;
    for (const auto& state : series_) {
        const Span<const ChartPoint> points = state->series.Points();
        if (points.IsEmpty()) {
            continue;
        }

        const double last = state->series.kind == ChartSeriesKind::Bars
                                ? points[points.Size() - 1].x + state->series.barWidth
                                : points[points.Size() - 1].x;
        min = found ? math::Min(min, points[0].x) : points[0].x;
        max = found ? math::Max(max, last) : last;
        found = true;
    }

    if (found) {
        (void)x_.SetDataRange(min, max);
    }
}

void XYChart::UpdateYRange() noexcept {
    if (!followY_) {
        return;
    }

    if (fixedYMin_) {
        (void)y_.SetDataRange(*fixedYMin_, *fixedYMax_);
        y_.Fit();
        return;
    }

    // 보이는 x 범위의 보이는 시리즈 값으로 정한다(+ 위아래 5%).
    double min = 0;
    double max = 0;
    bool found = false;
    for (const auto& state : series_) {
        if (!state->series.visible) {
            continue;
        }

        for (const ChartPoint& point : state->series.Points()) {
            if (point.x < x_.Start() || point.x > x_.End() || math::IsNaN(point.y)) {
                continue;
            }

            min = found ? math::Min(min, point.y) : point.y;
            max = found ? math::Max(max, point.y) : point.y;
            found = true;
        }

        const ChartSeriesKind kind = state->series.kind;
        if (found && (kind == ChartSeriesKind::Bars || kind == ChartSeriesKind::Area)) {
            min = math::Min(min, state->series.baseline);
            max = math::Max(max, state->series.baseline);
        }
    }

    if (!found) {
        min = 0;
        max = 1;
    }

    const double range = max - min > 0 ? max - min : 1.0;
    (void)y_.SetDataRange(min - range * XYChartAutoPadding, max + range * XYChartAutoPadding);
    y_.Fit();
}

Result<void> XYChart::ReduceSeries(SeriesState& state) noexcept {
    state.line.Clear();
    state.dots.Clear();
    state.bars.Clear();
    state.triangles.Clear();
    const ChartSeries& series = state.series;
    if (!series.visible) {
        return Result<void>::Success();
    }

    const Span<const ChartPoint> points = series.Points();
    switch (series.kind) {
    case ChartSeriesKind::Line:
        return series.antialias ? PlaceLine(points, x_, y_, state.line)
                                : ReduceLine(points, x_, y_, state.line);
    case ChartSeriesKind::Steps:
        return ReduceSteps(points, x_, y_, state.line);
    case ChartSeriesKind::Area: {
        auto reduced = ReduceLine(points, x_, y_, state.line);
        return reduced ? BuildAreaTriangles(state.line, ChartPixelY(y_, series.baseline),
                                            state.triangles)
                       : Move(reduced);
    }
    case ChartSeriesKind::Bars: {
        auto reduced = ReduceBars(points, series.barWidth, series.baseline, x_, y_, state.bars);
        const float baseline = ChartPixelY(y_, series.baseline);
        for (usize i = 0; reduced && i < state.bars.Size(); ++i) {
            const ChartBar& bar = state.bars[i];
            reduced = AppendQuad(state.triangles, {bar.x, math::Min(bar.y, baseline)},
                                 {bar.x + bar.width, math::Max(bar.y, baseline)});
        }

        return reduced;
    }
    case ChartSeriesKind::Points: {
        auto reduced = ReducePoints(points, x_, y_, state.dots);
        const float half = ChartPointVisualSize * 0.5f;
        for (usize i = 0; reduced && i < state.dots.Size(); ++i) {
            const Vec2 dot = state.dots[i];
            reduced = AppendQuad(state.triangles, {dot.x - half, dot.y - half},
                                 {dot.x + half, dot.y + half});
        }

        return reduced;
    }
    }

    return Result<void>::Success();
}

Result<void> XYChart::RebuildTickLabels() noexcept {
    // 큰 눈금마다 글자 하나다(모자라면 만들고 남으면 접는다).
    const auto fill = [&](Array<SharedPtr<TextLabel>>& labels, Span<const ChartTick> ticks,
                          bool time, double step, float size, bool si) noexcept -> Result<void> {
        usize used = 0;
        for (const ChartTick& tick : ticks) {
            if (!HasTickLabel(tick, size)) {
                continue;
            }

            scratch_.Clear();
            auto formatted = time ? FormatChartTime(tick.value, step, scratch_)
                                  : FormatChartValue(tick.value, step, si, scratch_);
            if (!formatted) {
                return formatted;
            }

            if (used == labels.Size()) {
                auto made = MakeValueLabel(scratch_.View());
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                // 오버레이 앞에 끼운다.
                auto added = TryInsertChild(ChildCount() - 1, made.Value());
                if (added) {
                    added = labels.TryPushBack(made.Value());
                }

                if (!added) {
                    return added;
                }
            } else {
                auto shaped = ShapeValueLabel(*labels[used], scratch_.View());
                if (!shaped) {
                    return shaped;
                }

                labels[used]->SetVisibility(Visibility::HitTestInvisible);
            }

            ++used;
        }

        for (usize i = used; i < labels.Size(); ++i) {
            labels[i]->SetVisibility(Visibility::Collapsed);
        }

        return Result<void>::Success();
    };

    const bool time = x_.Kind() == ChartAxisKind::Time;
    double xStep = 0;
    if (time && !roundTimeTicks_) {
        auto ticks = TimeTicks(x_, xTicks_);
        if (!ticks) {
            return ticks;
        }

        xStep = TimeTickPrecision(x_);
    } else {
        auto step = NiceTicks(x_, xTicks_, time ? XYChartTimeTickSpacing : ChartNiceMinSpacing);
        if (!step) {
            return Result<void>::Failure(step.Error());
        }

        xStep = step.Value();
    }

    auto yStep = NiceTicks(y_, yTicks_, ChartNiceMinSpacing * XYChartYTickSpacingScale);
    if (!yStep) {
        return Result<void>::Failure(yStep.Error());
    }

    yStep_ = yStep.Value();
    // y 축 SI 접두어는 보이는 시리즈가 모두 켰을 때만이다(단위가 섞이지 않게).
    bool ySi = false;
    for (const auto& state : series_) {
        if (state->series.visible) {
            if (!state->series.siPrefix) {
                ySi = false;
                break;
            }

            ySi = true;
        }
    }

    auto filled = fill(xLabels_, xTicks_.View(), time, xStep, x_.Size(), false);
    if (filled) {
        filled = fill(yLabels_, yTicks_.View(), false, yStep_, y_.Size(), ySi);
    }

    return filled;
}

Result<void> XYChart::Rebuild() noexcept {
    const Box2<float> plot = PlotBounds();
    x_.SetSize(plot.max.x - plot.min.x);
    y_.SetSize(plot.max.y - plot.min.y);
    if (fitPending_ && x_.Size() > 0) {
        fitPending_ = false;
        x_.Fit();
    }

    UpdateYRange();
    // 눈금 글자가 실패해도 줄이기는 새 축으로 한다(옛 줄이기가 새 축 위에 남지 않게). 첫 실패를
    // 돌려준다 — 호출자(Arrange)가 원인을 로그로 남긴다.
    auto rebuilt = RebuildTickLabels();
    // 범례 견본은 시리즈 모양(색·점선 — 색만으로 구분하지 않게)을 다시 읽는다.
    for (const auto& state : series_) {
        state->legend->SetAppearance(state->series.color,
                                     state->series.dashLength >= LineMinDashLength);
    }

    for (usize i = 0; i < series_.Size(); ++i) {
        auto reduced = ReduceSeries(*series_[i]);
        if (rebuilt && !reduced) {
            rebuilt = Move(reduced);
        }
    }

    bool hasData = false;
    for (const auto& state : series_) {
        hasData = hasData || !state->series.Points().IsEmpty();
    }

    empty_->SetVisibility(hasData ? Visibility::Collapsed : Visibility::HitTestInvisible);
    // 요약은 판독 글자와 x 범위를 옮겨 적으므로 둘이 정해진 뒤에 만든다.
    UpdateReadout();
    UpdateSummary();
    viewDirty_ = false;
    return rebuilt;
}

void XYChart::ViewChanged(bool startPull) noexcept {
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    UpdateSummary();
    if (!startPull || pull_) {
        return;
    }

    // 끌기를 놓은 뒤 한도 밖이면 프레임마다 당긴다(30.3절). 루트 차트(부모 없음)는 타이머 주인이
    // 될 수 없어 바로 끝까지 당긴다.
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        for (int32 i = 0; i < ChartImmediatePullSteps && x_.PullTowardLimits(); ++i) {
        }

        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { PullStep(); }));
    if (!timer) {
        Log::Warning(LogXYChart, "The chart scroll limit timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    pull_ = timer.Value();
}

void XYChart::PullStep() noexcept {
    if (dragging_) {
        return;
    }

    if (x_.PullTowardLimits()) {
        viewDirty_ = true;
        InvalidateArrangement();
        InvalidatePaint();
        return;
    }

    pull_.Reset();
}

void XYChart::UpdateReadout() noexcept {
    // Initialize 전에는 오버레이가 없다 — 값만 두고 Initialize 뒤 첫 배치에서 보인다.
    if (!overlay_) {
        return;
    }

    auto* overlay = &StaticElementCast<ChartOverlay>(*overlay_);

    if (!readoutX_) {
        overlay->Show(PlotBounds(), {});
        return;
    }

    // "x = …" 다음 줄마다 보이는 시리즈의 가장 가까운 표본 값이다.
    StringBuilder<> text(allocator_);
    scratch_.Clear();
    const bool time = x_.Kind() == ChartAxisKind::Time;
    auto built = xReadoutFormat_.IsBound() ? xReadoutFormat_.Execute(*readoutX_, scratch_)
                 : time ? FormatChartTime(*readoutX_, TimeTickPrecision(x_), scratch_)
                        : FormatChartValue(*readoutX_, 0, false, scratch_);
    if (built) {
        built = text.TryAppend("x = ");
    }

    if (built) {
        built = text.TryAppend(scratch_.View());
    }

    for (usize i = 0; built && i < series_.Size(); ++i) {
        const ChartSeries& series = series_[i]->series;
        const Span<const ChartPoint> points = series.Points();
        if (!series.visible || points.IsEmpty()) {
            continue;
        }

        usize low = 0;
        usize high = points.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (points[middle].x < *readoutX_) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        usize nearest = low < points.Size() ? low : points.Size() - 1;
        if (low > 0 && (low == points.Size() || math::Abs(points[low - 1].x - *readoutX_) <=
                                                    math::Abs(points[low].x - *readoutX_))) {
            nearest = low - 1;
        }

        scratch_.Clear();
        const double value = points[nearest].y;
        built = math::IsNaN(value) ? scratch_.TryAppend("-")
                : series.readoutFormat.IsBound()
                    ? series.readoutFormat.Execute(value, scratch_)
                    : FormatChartValue(value, 0, series.siPrefix, scratch_);
        if (built) {
            built = text.TryAppend("\n");
        }

        if (built) {
            built = text.TryAppend(series_[i]->shownName.View());
        }

        if (built) {
            built = text.TryAppend(": ");
        }

        if (built) {
            built = text.TryAppend(scratch_.View());
        }
    }

    if (built) {
        built = ShapeValueLabel(*overlay->Label(), text.View());
    }

    if (!built) {
        Log::Warning(LogXYChart, "The chart readout could not be shown: {Error}",
                     ErrorCodeName(built.Error()));
        overlay->Show(PlotBounds(), {});
        return;
    }

    // 커서가 그림 영역 밖이면(끌기·Ctrl+휠 이동 뒤) 판독 값은 두고 그리지 않는다.
    const double pixel = x_.ToPixel(*readoutX_);
    if (!(pixel >= 0 && pixel <= static_cast<double>(x_.Size()))) {
        overlay->Show(PlotBounds(), {});
        return;
    }

    overlay->Show(PlotBounds(), static_cast<float>(pixel));
}

void XYChart::UpdateSummary() noexcept {
    // 접근성 요약: 제목, 시리즈 이름, 보이는 x 범위, 판독 값.
    summary_.Clear();
    auto built = summary_.TryAppend(titleShown_.View());
    for (usize i = 0; built && i < series_.Size(); ++i) {
        // 제목이 없으면 시리즈 이름부터 읽는다.
        built = i != 0                   ? summary_.TryAppend(", ")
                : !titleShown_.IsEmpty() ? summary_.TryAppend(": ")
                                         : Result<void>::Success();
        if (built) {
            built = summary_.TryAppend(series_[i]->shownName.View());
        }
    }

    // 보이는 x 범위다("; x 0 s – 10 s").
    if (built && x_.Size() > 0) {
        const bool time = x_.Kind() == ChartAxisKind::Time;
        const auto format = [&](double value) noexcept {
            return time ? FormatChartTime(value, TimeTickPrecision(x_), summary_)
                        : FormatChartValue(value, 0, false, summary_);
        };
        built = summary_.TryAppend("; x ");
        if (built) {
            built = format(x_.Start());
        }

        if (built) {
            built = summary_.TryAppend(" – ");
        }

        if (built) {
            built = format(x_.End());
        }
    }

    if (built && overlay_) {
        if (const TextLabel* readout = StaticElementCast<ChartOverlay>(*overlay_).Label();
            readout && readoutX_) {
            built = summary_.TryAppend("; ");
            if (built) {
                built = summary_.TryAppend(readout->GetText());
            }
        }
    }

    if (!built) {
        Log::Warning(LogXYChart, "The chart accessibility summary could not be built: {Error}",
                     ErrorCodeName(built.Error()));
    }
}

Vec2 XYChart::ComputeDesiredSize(float) const noexcept {
    return XYChartDefaultSize;
}

Result<void> XYChart::Arrange(const Geometry& geometry) noexcept {
    const bool resized = !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (viewDirty_ || resized) {
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogXYChart, "The chart could not be rebuilt: {Error}",
                         ErrorCodeName(rebuilt.Error()));
        }
    }

    const Box2<float> plot = PlotBounds();
    const auto place = [&geometry](Element& child, Vec2 at) noexcept {
        return child.GetVisibility() == Visibility::Collapsed
                   ? Result<void>::Success()
                   : child.ArrangeIfNeeded(geometry.MakeChild(child.GetDesiredSize(),
                                                              {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    auto arranged = place(*title_, {plot.min.x, 0});
    if (arranged) {
        const Vec2 size = empty_->GetDesiredSize();
        arranged = place(*empty_, {(plot.min.x + plot.max.x - size.x) * 0.5f,
                                   (plot.min.y + plot.max.y - size.y) * 0.5f});
    }

    usize label = 0;
    float previousRight = 0;
    for (const ChartTick& tick : xTicks_) {
        if (!arranged || !HasTickLabel(tick, x_.Size()) || label >= xLabels_.Size()) {
            continue;
        }

        TextLabel& text = *xLabels_[label++];
        // 끝 눈금의 글자가 오른쪽 밖에서 잘리지 않게 한다. 앞 글자와 겹칠 자리면 옮기지 않는다.
        const float width = text.GetDesiredSize().x;
        const float centered = plot.min.x + tick.pixel - width * 0.5f;
        const float inside = math::Min(centered, geometry.size.x - width);
        const float x = inside >= previousRight ? inside : centered;
        previousRight = x + width + style_.axisLabelGap;
        arranged = place(text, {x, plot.max.y + style_.axisLabelGap * 0.5f});
    }

    label = 0;
    for (const ChartTick& tick : yTicks_) {
        if (!arranged || !HasTickLabel(tick, y_.Size()) || label >= yLabels_.Size()) {
            continue;
        }

        TextLabel& text = *yLabels_[label++];
        const Vec2 size = text.GetDesiredSize();
        const float y = plot.max.y - tick.pixel - size.y * 0.5f;
        arranged = place(text, {plot.min.x - style_.axisLabelGap - size.x, y});
    }

    // 범례는 위 오른쪽에서 왼쪽으로 쌓는다.
    float right = plot.max.x;
    for (usize i = series_.Size(); arranged && i > 0; --i) {
        ChartLegendItem& item = *series_[i - 1]->legend;
        const Vec2 size = item.GetDesiredSize();
        right -= size.x;
        arranged = place(item, {right, (style_.plotMargin.y - size.y) * 0.5f});
        right -= style_.legendSpacing;
    }

    if (arranged) {
        arranged = overlay_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    }

    return arranged;
}

Result<void> XYChart::OnPaint(PaintList& list, int32 layer) const noexcept {
    const ThemeColors& theme = list.Theme();
    const Geometry& geometry = GetGeometry();
    const Box2<float> plot = PlotBounds();
    const Vec2 plotSize = plot.max - plot.min;
    const Geometry plotGeometry =
        geometry.MakeChild(plotSize, {1, 0, 0, 1, plot.min.x, plot.min.y}, {}, {});
    auto painted = list.TryAddBrush(plotGeometry, Solid(), theme.Get(ThemeSlot::Recessed), layer);
    // 격자선: y 눈금마다 가로, x 큰 눈금마다 세로(White25)다.
    const LinearColor grid = theme.Get(ThemeSlot::White25);
    for (const ChartTick& tick : yTicks_) {
        if (!painted) {
            break;
        }

        const float y = math::Round(plotSize.y - tick.pixel);
        const Vec2 line[] = {{0, y}, {plotSize.x, y}};
        painted = list.TryAddLines(plotGeometry, line,
                                   {.color = grid, .thickness = GridThickness, .antialias = false},
                                   layer);
    }

    for (const ChartTick& tick : xTicks_) {
        if (!painted || !tick.major || tick.pixel < 0 || tick.pixel > plotSize.x) {
            continue;
        }

        const float x = math::Round(tick.pixel);
        const Vec2 line[] = {{x, 0}, {x, plotSize.y}};
        painted = list.TryAddLines(plotGeometry, line,
                                   {.color = grid, .thickness = GridThickness, .antialias = false},
                                   layer);
    }

    if (!painted) {
        return painted;
    }

    // 시리즈는 그림 영역에서 잘라 그린다.
    auto clipped = list.PushClip(plotGeometry);
    if (!clipped) {
        return clipped;
    }

    for (const auto& state : series_) {
        const ChartSeries& series = state->series;
        if (!series.visible) {
            continue;
        }

        Result<void> drawn = Result<void>::Success();
        if (!state->triangles.IsEmpty()) {
            LinearColor fill = series.color;
            fill.a *= series.kind == ChartSeriesKind::Area ? AreaFillAlpha : 1.0f;
            for (usize first = 0; drawn && first < state->triangles.Size();
                 first += MaxPaintLinePoints - MaxPaintLinePoints % 3) {
                const usize remaining = state->triangles.Size() - first;
                const usize limit = MaxPaintLinePoints - MaxPaintLinePoints % 3;
                const usize count = remaining < limit ? remaining : limit;
                drawn = list.TryAddTriangles(
                    plotGeometry, state->triangles.View().Slice(first, count), fill, layer);
            }
        }

        const ChartPolyline& line = state->line;
        const LineStyle style{.color = series.color,
                              .thickness = series.thickness,
                              .antialias = series.antialias,
                              .dashLength = series.dashLength};
        for (usize batch = 0; drawn && batch < line.starts.Size(); ++batch) {
            const usize begin = line.starts[batch];
            const usize end =
                batch + 1 < line.starts.Size() ? line.starts[batch + 1] : line.points.Size();
            // 한 기록 점 수 상한을 넘으면 마지막 점을 겹쳐 나눈다.
            for (usize first = begin; drawn && first + 1 < end; first += MaxPaintLinePoints - 1) {
                const usize count =
                    end - first < MaxPaintLinePoints ? end - first : MaxPaintLinePoints;
                drawn = list.TryAddLines(plotGeometry, line.points.View().Slice(first, count),
                                         style, layer);
            }
        }

        if (!drawn && state->warnedRevision != series.Revision() + 1) {
            state->warnedRevision = series.Revision() + 1;
            Log::Warning(LogXYChart, "Chart series {Name} could not be drawn: {Error}",
                         series.Name(), ErrorCodeName(drawn.Error()));
        }
    }

    list.PopClip();
    // 축 선(왼쪽·아래)이다.
    const LinearColor axis = theme.Get(ThemeSlot::White25);
    const Vec2 axes[] = {{0, 0},
                         {0, math::Round(plotSize.y) - 1},
                         {math::Round(plotSize.x), math::Round(plotSize.y) - 1}};
    return list.TryAddLines(plotGeometry, axes,
                            {.color = axis, .thickness = GridThickness, .antialias = false}, layer);
}

Optional<Vec2> XYChart::PlotLocal(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const Vec2 local = inverse.Apply(position);
    const Box2<float> plot = PlotBounds();
    return Vec2{local.x - plot.min.x, local.y - plot.min.y};
}

bool XYChart::ModifierDown(uint32 user, bool control) const noexcept {
    const Application* app = Application::Find(*this);
    return app && (control ? app->IsControlDown(user) : app->IsShiftDown(user));
}

PointerReply XYChart::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = PlotLocal(event.position);
    if (!local) {
        return Element::OnPointerEvent(event);
    }

    const Box2<float> plot = PlotBounds();
    const Vec2 size = plot.max - plot.min;
    const bool inside = local->x >= 0 && local->y >= 0 && local->x <= size.x && local->y <= size.y;
    switch (event.type) {
    case PointerEventType::Wheel: {
        if (!inside || event.wheel == 0) {
            break;
        }

        // UE STimingView::OnMouseWheel: 휠 = 가로 확대, Ctrl = 가로 이동, Shift = 세로 확대.
        if (ModifierDown(event.userId, true)) {
            x_.Pan(-static_cast<double>(XYChartWheelPanPixels * event.wheel));
        } else if (ModifierDown(event.userId, false)) {
            followY_ = false;
            (void)y_.ZoomAt(event.wheel, static_cast<double>(size.y - local->y));
        } else {
            (void)x_.ZoomAt(event.wheel, static_cast<double>(local->x));
        }

        ViewChanged(true);
        return {.handled = true};
    }
    case PointerEventType::Down:
        if (!inside || (event.button != input::MouseButton::Left &&
                        event.button != input::MouseButton::Right)) {
            break;
        }

        // 끌기 이동(UE: Ctrl은 가로만, Shift는 세로만)이다.
        dragging_ = true;
        dragLast_ = event.position;
        dragHorizontal_ = !ModifierDown(event.userId, false);
        dragVertical_ = !ModifierDown(event.userId, true);
        return {.handled = true, .capture = true};
    case PointerEventType::Move:
        if (dragging_) {
            const Vec2 delta = event.position - dragLast_;
            dragLast_ = event.position;
            if (dragHorizontal_) {
                x_.Pan(-static_cast<double>(delta.x));
            }

            if (dragVertical_ && delta.y != 0) {
                followY_ = false;
                y_.Pan(static_cast<double>(delta.y));
            }

            ViewChanged(false);
            return {.handled = true};
        }

        if (inside) {
            SetReadoutX(x_.FromPixel(static_cast<double>(local->x)));
        } else if (readoutX_) {
            SetReadoutX({});
        }

        break;
    case PointerEventType::Up:
        if (dragging_) {
            dragging_ = false;
            ViewChanged(true);
            return {.handled = true, .releaseCapture = true};
        }

        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void XYChart::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (dragging_) {
        dragging_ = false;
        ViewChanged(true);
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

void XYChart::OnMouseLeave(uint32 user) noexcept {
    if (readoutX_ && !dragging_) {
        SetReadoutX({});
    }

    Element::OnMouseLeave(user);
}

bool XYChart::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply XYChart::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    // +·−: 가운데 기준 ×1.25(UE). Ctrl+←·→: 보이는 기간 5% 이동(UE). ←·→: 판독 커서 이동(Rocks).
    // Home: 전체 맞춤(Rocks).
    if (pressed == input::Key::Equals || pressed == input::Key::NumpadAdd ||
        pressed == input::Key::Minus || pressed == input::Key::NumpadSubtract) {
        const bool in = pressed == input::Key::Equals || pressed == input::Key::NumpadAdd;
        (void)x_.ZoomBy(in ? XYChartKeyZoom : 1.0 / XYChartKeyZoom);
        ViewChanged(true);
        return KeyReply::Handled();
    }

    if (pressed == input::Key::Home) {
        Fit();
        return KeyReply::Handled();
    }

    const bool left = pressed == input::Key::Left;
    const bool right = pressed == input::Key::Right;
    if (!left && !right) {
        return Element::OnKeyEvent(key);
    }

    if (key.chord.control) {
        const double pixels = static_cast<double>(x_.Size()) * XYChartKeyPanFraction;
        x_.Pan(left ? -pixels : pixels);
        ViewChanged(true);
        return KeyReply::Handled();
    }

    // 첫 보이는 시리즈의 이웃 표본으로 판독 커서를 옮긴다.
    for (const auto& state : series_) {
        const Span<const ChartPoint> points = state->series.Points();
        if (!state->series.visible || points.IsEmpty()) {
            continue;
        }

        // ←는 x < from인 마지막 표본, →는 x > from인 첫 표본이다(같은 x 표본이 여럿이어도
        // 넘어간다). 없으면 끝 표본에 머문다.
        const double from = readoutX_ ? *readoutX_ : x_.FromPixel(x_.Size() * 0.5);
        usize low = 0;
        usize high = points.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const bool before = left ? points[middle].x < from : points[middle].x <= from;
            if (before) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        usize target = left ? (low > 0 ? low - 1 : 0) : low;
        target = target < points.Size() ? target : points.Size() - 1;
        const double next = points[target].x;
        // 보이는 범위 밖이면 그 점이 보이게 옮긴다.
        if (next < x_.Start() || next > x_.End()) {
            x_.Pan(x_.ToPixel(next) - x_.Size() * 0.5);
            ViewChanged(true);
        }

        SetReadoutX(next);
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

AccessibleRole XYChart::GetAccessibleRole() const noexcept {
    return AccessibleRole::Group;
}

Text XYChart::DefaultAccessibleText() const noexcept {
    return Text::FromValue(summary_.View());
}

} // namespace rocks::ui
