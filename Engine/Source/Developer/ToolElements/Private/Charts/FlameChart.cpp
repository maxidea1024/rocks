#include "FlameHighlight.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Charts/FlameChart.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogFlameChart{"UiFramework.Charts"};
// 눈금자 색(UE TimeRulerTrack 192–247 — 짝수 번째 작은 눈금 0.3, 홀수 0.25, 큰 눈금 0.4, 글자 0.8,
// 범위 밖 글자 (0.7, 0.5, 0.5))이다.
constexpr LinearColor RulerTenthColor{0.3f, 0.3f, 0.3f, 1};
constexpr LinearColor RulerMinorColor{0.25f, 0.25f, 0.25f, 1};
constexpr LinearColor RulerMajorColor{0.4f, 0.4f, 0.4f, 1};
constexpr LinearColor RulerTextColor{0.8f, 0.8f, 0.8f, 1};
constexpr LinearColor RulerInvalidTextColor{0.7f, 0.5f, 0.5f, 1};
constexpr float RulerTickWidth = 1;
// 세로 스크롤 한 칸(UE 16 × 3)·맞춤 여유다.
constexpr float ScrollStep = 48;
constexpr double FitMargin = 0.05;
constexpr double MinFitSpan = 1.0e-6;
constexpr double KeyZoom = 1.25;
constexpr double KeyPanFraction = 0.05;
// 길이 글자 정밀도(길이의 1%)다.
constexpr double DurationPrecision = 0.01;
// UE FLinearColor::GetLuminance 가중치다.
constexpr float LuminanceR = 0.3f;
constexpr float LuminanceG = 0.59f;
constexpr float LuminanceB = 0.11f;
constexpr float ByteScale = 1.0f / 255.0f;
// 접근성 요약 문구다(제목은 차트 제목, 수는 plural, 고른 구간 이름은 실행 중 값).
constexpr TextLiteral FlameSummaryText =
    Loc("ToolElements.FlameChart.Summary",
        "{Title}: {Tracks, plural, one {# track} other {# tracks}}, "
        "{Events, plural, one {# event} other {# events}}",
        {.note = "Screen reader summary of a flame chart; Title is the chart title."});
constexpr TextLiteral FlameUntitledSummaryText =
    Loc("ToolElements.FlameChart.UntitledSummary",
        "{Tracks, plural, one {# track} other {# tracks}}, "
        "{Events, plural, one {# event} other {# events}}",
        {.note = "Screen reader summary of a flame chart without a title."});
constexpr TextLiteral FlameSelectedSummaryText =
    Loc("ToolElements.FlameChart.SelectedSummary", "{Summary}; selected {Name}",
        {.note = "Summary is the chart summary; Name is the selected event name."});
// hover 툴팁 문구다(이름·길이·시작은 실행 중 값).
constexpr TextLiteral FlameEventToolTipText =
    Loc("ToolElements.FlameChart.EventToolTip", "{Name}\nDuration: {Duration}\nStart: {Start}",
        {.note = "Tooltip of a profiler event; Duration and Start are times such as 1.25 ms."});
// 이름 없는 구간을 툴팁에 보일 기호다.
constexpr TextLiteral FlameUnnamedEventText = Invariant("-");

Brush Solid() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

// ARGB를 선형 색으로 바꾼다(UE: 바이트 / 255 그대로).
LinearColor FromArgb(uint32 color) noexcept {
    return {static_cast<float>((color >> 16) & 0xFF) * ByteScale,
            static_cast<float>((color >> 8) & 0xFF) * ByteScale,
            static_cast<float>(color & 0xFF) * ByteScale,
            static_cast<float>((color >> 24) & 0xFF) * ByteScale};
}

LinearColor Brighter(LinearColor color) noexcept {
    return {color.r * FlameBorderBrightness, color.g * FlameBorderBrightness,
            color.b * FlameBorderBrightness, color.a};
}

// 시작 ≤ t인 구간 다음 번호(앞쪽 최대 끝 ≥ t인 첫 번호)다.
usize FirstEndingAfter(Span<const double> maxEnd, double t) noexcept {
    usize low = 0;
    usize high = maxEnd.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (maxEnd[middle] < t) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

} // namespace

// 트랙 하나다: 이름 레이블(트리 밖), 깊이별 구간(빌림)과 앞쪽 최대 끝 시각.
struct FlameChart::Track {
    explicit Track(Allocator& allocator) noexcept : depths(allocator), maxEnds(allocator) {
    }

    Text name;
    SharedPtr<TextLabel> label;
    Array<Span<const FlameEvent>> depths;
    Array<Array<double>> maxEnds;
    uint64 revision = 0;
};

FlameChart::FlameChart(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      names_(allocator), tracks_(allocator), boxes_(allocator), texts_(allocator),
      textPool_(allocator), ticks_(allocator), rulerLabels_(allocator), scratch_(allocator) {
    // 눈금자 글자·구간 글자가 위젯 밖으로 나가지 않게 자른다(UE EWidgetClipping::ClipToBounds).
    SetClipToBounds(true);
}

FlameChart::~FlameChart() noexcept = default;

Result<SharedPtr<TextLabel>> FlameChart::MakeValueLabel(StringView text) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return label;
    }

    auto shaped = ShapeValueLabel(*label.Value(), text);
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    return label;
}

Result<void> FlameChart::ShapeValueLabel(TextLabel& label, StringView text) noexcept {
    return label.ShapeValue(*shaper_, text, fontSize_);
}

Result<SharedPtr<TextLabel>> FlameChart::MakeNameLabel(const Text& text) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_, text, fontSize_);
    if (!label) {
        return label;
    }

    // 해석·셰이핑 실패는 레이블이 Error로 남기고 원문 패턴이나 앞 글자를 둔다(붙기 전에 만들어
    // 문맥 훅이 풀 때와 같은 결과). 할당 실패만 오류다.
    if (const UiHostServices* host = FindUiHostServices(); host && host->TextContext().IsValid()) {
        if (auto refreshed = label.Value()->RefreshText(host->TextContext());
            !refreshed && refreshed.Error() == ErrorCode::OutOfMemory) {
            return Result<SharedPtr<TextLabel>>::Failure(refreshed.Error());
        }
    }

    return label;
}

void FlameChart::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_) {
        return;
    }

    // 레이블이 실패를 Error로 남기고 앞 글자나 원문 패턴을 둔다. 첫 실패(무효 문맥이면
    // InvalidArgument — 문맥 없는 호스트)를 함께 남긴다.
    const TextContextSnapshot& context = host.TextContext();
    auto refreshed = title_->RefreshText(context);
    for (usize i = 0; i < tracks_.Size(); ++i) {
        if (auto track = tracks_[i]->label->RefreshText(context); refreshed && !track) {
            refreshed = Move(track);
        }
    }

    if (!refreshed) {
        Log::Error(LogFlameChart,
                   "The flame chart could not refresh its title and track names: {Error}",
                   ErrorCodeName(refreshed.Error()));
    }

    // 값 레이블(눈금자·상자 글자)은 묶지 않았다 — 글꼴 언어가 바뀌었을 수 있으므로 다음 배치에서
    // 화면을 다시 짓는다. ShapeValue가 같은 글자·셰이퍼 세대면 건너뛴다(9.3절 LZ3f4).
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

void FlameChart::ApplyStyles(const UiHostServices& host) noexcept {
    // 들여쓰기가 바뀌면 자른 상자 글자를 다시 계산한다.
    const ChartStyle* style = host.FindStyle<ChartStyle>(ChartStyleName);
    const float indent = (style ? *style : DefaultChartStyle()).flameTextIndent;
    if (indent != textIndent_) {
        textIndent_ = indent;
        viewDirty_ = true;
        InvalidateLayout();
        InvalidatePaint();
    }
}

const TextLabel* FlameChart::Title() const noexcept {
    return title_.Get();
}

const TextLabel* FlameChart::TrackLabel(usize track) const noexcept {
    return track < tracks_.Size() ? tracks_[track]->label.Get() : nullptr;
}

Result<void> FlameChart::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    layout_ = args.layout;
    auto title = MakeNameLabel(BlankIfEmpty(args.title));
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    title_ = title.Value();
    titleText_ = args.title.Clone();
    // 고름 외곽선·범위 띠는 오버레이 자식이 그린다(고름이 바뀐 프레임에 구간을 다시 기록하지 않게).
    auto highlight = SharedPtr<FlameHighlight>::TryMake(allocator_, allocator_);
    if (!highlight) {
        return Result<void>::Failure(highlight.Error());
    }

    if (auto added = TryAddChild(highlight.Value()); !added) {
        return added;
    }

    highlight_ = highlight.Value();
    auto tip = SetToolTipFactory(
        ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
    if (!tip) {
        return tip;
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> FlameChart::SetNames(Span<const StringView> names) noexcept {
    Array<String> copied(allocator_);
    auto reserved = copied.TryReserve(names.Size());
    for (usize i = 0; reserved && i < names.Size(); ++i) {
        String name(allocator_);
        reserved = name.TryAssign(names[i]);
        if (reserved) {
            reserved = copied.TryPushBack(Move(name));
        }
    }

    if (!reserved) {
        return reserved;
    }

    names_ = Move(copied);
    ViewChanged(false);
    return Result<void>::Success();
}

Result<usize> FlameChart::AddTrack(const Text& name) noexcept {
    if (!initialized_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    if (name.IsEmpty()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    auto track = UniquePtr<Track>::TryMake(allocator_, allocator_);
    if (!track) {
        return Result<usize>::Failure(track.Error());
    }

    auto label = MakeNameLabel(name);
    if (!label) {
        return Result<usize>::Failure(label.Error());
    }

    track.Value()->name = name.Clone();
    track.Value()->label = label.Value();
    if (auto pushed = tracks_.TryPushBack(Move(track.Value())); !pushed) {
        return Result<usize>::Failure(pushed.Error());
    }

    ViewChanged(false);
    return Result<usize>::Success(tracks_.Size() - 1);
}

Result<void> FlameChart::SetTrack(usize track, Span<const Span<const FlameEvent>> depths,
                                  uint64 revision) noexcept {
    if (track >= tracks_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 깊이마다 시작 오름차순·유한·end ≥ start를 본다.
    for (usize depth = 0; depth < depths.Size(); ++depth) {
        const Span<const FlameEvent> events = depths[depth];
        for (usize i = 0; i < events.Size(); ++i) {
            const FlameEvent& event = events[i];
            if (!math::IsFinite(event.start) || !math::IsFinite(event.end) ||
                event.end < event.start || (i > 0 && event.start < events[i - 1].start)) {
                Log::Warning(LogFlameChart,
                             "Flame track {Track} rejected depth {Depth}: event {Index} is not "
                             "finite, ends before it starts or starts before the previous one",
                             tracks_[track]->name.SourcePattern(), depth, i);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 앞쪽 최대 끝 시각(이진 탐색용)을 만든다.
    Array<Span<const FlameEvent>> borrowed(allocator_);
    Array<Array<double>> maxEnds(allocator_);
    auto built = borrowed.TryReserve(depths.Size());
    if (built) {
        built = maxEnds.TryReserve(depths.Size());
    }

    for (usize depth = 0; built && depth < depths.Size(); ++depth) {
        Array<double> ends(allocator_);
        built = ends.TryResize(depths[depth].Size());
        double running = -platform::PlatformMath::Infinity<double>();
        for (usize i = 0; built && i < depths[depth].Size(); ++i) {
            running = math::Max(running, depths[depth][i].end);
            ends[i] = running;
        }

        if (built) {
            (void)borrowed.TryPushBack(depths[depth]);
            (void)maxEnds.TryPushBack(Move(ends));
        }
    }

    if (!built) {
        return built;
    }

    Track& state = *tracks_[track];
    state.depths = Move(borrowed);
    state.maxEnds = Move(maxEnds);
    state.revision = revision;
    if (selected_ && selected_->track == track) {
        selected_.Reset();
        UpdateHighlight();
    }

    // 새 자료에서 옛 번호의 hover는 다른 구간을 가리킨다 — 툴팁을 지운다.
    if (hovered_ && hovered_->track == track) {
        SetHovered({});
    }

    UpdateDataRange();
    if (!fitted_) {
        fitted_ = true;
        fitPending_ = true;
    }

    ViewChanged(false);
    return Result<void>::Success();
}

void FlameChart::SetLayout(FlameLayout layout) noexcept {
    layout_ = layout;
    ViewChanged(false);
}

void FlameChart::SetOnSelected(SelectedHandler&& handler) noexcept {
    onSelected_ = Move(handler);
}

void FlameChart::SetOnRangeSelected(RangeHandler&& handler) noexcept {
    onRangeSelected_ = Move(handler);
}

void FlameChart::Refresh() noexcept {
    ViewChanged(false);
}

void FlameChart::Fit() noexcept {
    x_.Fit();
    ViewChanged(false);
}

void FlameChart::FitTo(double start, double end) noexcept {
    const double duration = end - start;
    if (!math::IsFinite(duration) || duration < 0 || x_.Size() <= 0) {
        return;
    }

    // 앞뒤 5% 여유를 둔다. 길이 0 구간은 최소 폭(1 µs)으로 본다.
    const double margin = duration * FitMargin;
    const double span = duration > 0 ? duration + margin * 2 : MinFitSpan;
    (void)x_.SetView(start - margin - (duration > 0 ? 0.0 : span * 0.5),
                     static_cast<double>(x_.Size()) / span);
    ViewChanged(false);
}

ChartAxis& FlameChart::TimeAxis() noexcept {
    return x_;
}

const ChartAxis& FlameChart::TimeAxis() const noexcept {
    return x_;
}

Optional<FlameSelection> FlameChart::Selected() const noexcept {
    return selected_;
}

Result<void> FlameChart::SetSelected(Optional<FlameSelection> selection) noexcept {
    if (selection && !Event(*selection)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (selection) {
        Select(*selection, false);
    } else {
        selected_.Reset();
        UpdateHighlight();
    }

    return Result<void>::Success();
}

bool FlameChart::SelectedRange(double& start, double& end) const noexcept {
    start = rangeStart_;
    end = rangeEnd_;
    return hasRange_;
}

const FlameEvent* FlameChart::Event(const FlameSelection& selection) const noexcept {
    if (selection.track >= tracks_.Size()) {
        return nullptr;
    }

    const Track& track = *tracks_[selection.track];
    if (selection.depth >= track.depths.Size() ||
        selection.index >= track.depths[selection.depth].Size()) {
        return nullptr;
    }

    return &track.depths[selection.depth][selection.index];
}

StringView FlameChart::EventName(const FlameEvent& event) const noexcept {
    return event.nameIndex < names_.Size() ? names_[event.nameIndex].View() : StringView{};
}

Span<const FlameDrawBox> FlameChart::DrawnBoxes() const noexcept {
    return boxes_.View();
}

usize FlameChart::VisitedEventCount() const noexcept {
    return visited_;
}

usize FlameChart::EventCount() const noexcept {
    usize count = 0;
    for (const auto& track : tracks_) {
        for (const Span<const FlameEvent>& events : track->depths) {
            count += events.Size();
        }
    }

    return count;
}

usize FlameChart::DrawnTextCount() const noexcept {
    return texts_.Size();
}

float FlameChart::DrawnTextX(usize index) const noexcept {
    return index < texts_.Size() ? texts_[index].x : 0.0f;
}

usize FlameChart::DrawnTextClusterCount(usize index) const noexcept {
    const TextLabel* label = DrawnText(index);
    return label ? label->ShapedClusters().Size() : 0;
}

const TextLabel* FlameChart::DrawnText(usize index) const noexcept {
    return index < texts_.Size() ? textPool_[texts_[index].pool].Get() : nullptr;
}

Box2<float> FlameChart::PlotBounds() const noexcept {
    const Vec2 size = GetGeometry().size;
    return {{0, FlameRulerHeight}, {size.x, math::Max(FlameRulerHeight, size.y)}};
}

float FlameChart::RowHeight() const noexcept {
    return layout_ == FlameLayout::Normal ? FlameNormalRowHeight : FlameCompactRowHeight;
}

float FlameChart::RowTop(usize track, usize depth) const noexcept {
    const float pitch =
        RowHeight() + (layout_ == FlameLayout::Normal ? FlameNormalRowGap : FlameCompactRowGap);
    float y = PlotBounds().min.y - scrollY_;
    for (usize i = 0; i < track && i < tracks_.Size(); ++i) {
        y += FlameTrackHeaderHeight + pitch * static_cast<float>(tracks_[i]->depths.Size());
    }

    return y + FlameTrackHeaderHeight + pitch * static_cast<float>(depth);
}

float FlameChart::ContentHeight() const noexcept {
    const Box2<float> plot = PlotBounds();
    return RowTop(tracks_.Size(), 0) - FlameTrackHeaderHeight - (plot.min.y - scrollY_);
}

void FlameChart::ClampScroll() noexcept {
    const Box2<float> plot = PlotBounds();
    const float visible = plot.max.y - plot.min.y;
    const float maximum = math::Max(0.0f, ContentHeight() - visible);
    scrollY_ = math::Clamp(scrollY_, 0.0f, maximum);
}

void FlameChart::UpdateDataRange() noexcept {
    double min = 0;
    double max = 0;
    bool found = false;
    for (const auto& track : tracks_) {
        for (usize depth = 0; depth < track->depths.Size(); ++depth) {
            const Span<const FlameEvent> events = track->depths[depth];
            if (events.IsEmpty()) {
                continue;
            }

            const double end = track->maxEnds[depth][events.Size() - 1];
            min = found ? math::Min(min, events[0].start) : events[0].start;
            max = found ? math::Max(max, end) : end;
            found = true;
        }
    }

    if (found) {
        (void)x_.SetDataRange(min, max);
    }
}

Result<void> FlameChart::AddEventText(const FlameEvent& event, float x1, float width, usize track,
                                      usize depth, LinearColor fill) noexcept {
    // 이름(넓으면 길이 덧붙임 — UE 60–70행)을 들어가는 글자까지 쓴다(UE
    // FindLastWholeCharacterIndexBeforeOffset).
    const StringView name = EventName(event);
    // 문턱은 UE처럼 글자 수(UE Len — byte 수가 아니다)로 잰다.
    auto characters = name.TryCountCodePoints();
    if (!characters) {
        return Result<void>::Failure(characters.Error());
    }

    scratch_.Clear();
    auto built = scratch_.TryAppend(name);
    const float durationWidth =
        static_cast<float>(characters.Value()) * FlameDurationCharWidth + FlameDurationExtra;
    if (built && width > durationWidth) {
        const double duration = event.end - event.start;
        built = scratch_.TryAppend(" (");
        if (built) {
            built = FormatChartTime(
                duration, math::Max(duration * DurationPrecision, ChartTimeMinPrecision), scratch_);
        }

        if (built) {
            built = scratch_.TryAppend(")");
        }
    }

    if (!built) {
        return built;
    }

    const usize pool = texts_.Size();
    if (pool == textPool_.Size()) {
        auto made = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto added = textPool_.TryPushBack(made.Value());
        if (!added) {
            return added;
        }
    }

    TextLabel& label = *textPool_[pool];
    auto shaped = ShapeValueLabel(label, scratch_.View());
    if (!shaped) {
        return shaped;
    }

    // 들어가는 마지막 온전한 글자까지 자른다.
    const float available = width - textIndent_;
    float advance = 0;
    usize fits = 0;
    for (const text::TextCluster& cluster : label.ShapedClusters()) {
        if (advance + cluster.advance > available) {
            break;
        }

        advance += cluster.advance;
        fits = cluster.byteEnd;
    }

    if (fits == 0) {
        return Result<void>::Success();
    }

    if (fits < scratch_.View().ByteCount()) {
        shaped = ShapeValueLabel(label, scratch_.View().SliceBytes(0, fits));
        if (!shaped) {
            return shaped;
        }
    }

    // 어두운 채움(밝기 < 0.4)에는 흰 글자다(UE 면적 규칙).
    const float luminance = fill.r * LuminanceR + fill.g * LuminanceG + fill.b * LuminanceB;
    label.SetColor(luminance < FlameDarkLuminance ? LinearColor{1, 1, 1, 1}
                                                  : LinearColor{0, 0, 0, 1});
    return texts_.TryPushBack({pool, x1 + textIndent_, track, depth});
}

Result<void> FlameChart::BuildTrack(usize trackIndex) noexcept {
    const Track& track = *tracks_[trackIndex];
    const double width = static_cast<double>(x_.Size());
    const double viewStart = x_.Start();
    const double viewEnd = x_.End();
    for (usize depth = 0; depth < track.depths.Size(); ++depth) {
        const Span<const FlameEvent> events = track.depths[depth];
        double lastX2 = -1;
        // 병합 상자(폭 ≤ 2 px — 같은 깊이·같은 색끼리)다.
        bool merging = false;
        double mergeX1 = 0;
        double mergeX2 = 0;
        uint32 mergeColor = 0;
        const auto flush = [&]() noexcept -> Result<void> {
            if (!merging || mergeX2 <= mergeX1) {
                merging = false;
                return Result<void>::Success();
            }

            merging = false;
            return boxes_.TryPushBack({static_cast<float>(mergeX1),
                                       static_cast<float>(mergeX2 - mergeX1), trackIndex, depth,
                                       Brighter(FromArgb(mergeColor)), FlameBoxKind::Merged});
        };
        for (usize i = FirstEndingAfter(track.maxEnds[depth].View(), viewStart);
             i < events.Size() && events[i].start <= viewEnd; ++i) {
            const FlameEvent& event = events[i];
            ++visited_;
            double x1 = math::Round(x_.ToPixel(event.start));
            if (x1 > width) {
                break;
            }

            double x2 = math::Round(x_.ToPixel(event.end));
            if (x2 < 0) {
                continue;
            }

            // 최소 1 px(빈 구간 포함), 화면 밖은 ±2 px로 자른다.
            if (x1 == x2) {
                x2 = x1 + 1;
            }

            x1 = math::Max(x1, -static_cast<double>(FlameOffscreenPixels));
            x2 = math::Min(x2, width + FlameOffscreenPixels);
            const double w = x2 - x1;
            // 같은 화소에서 끝난 직후의 1 px 구간은 그리지 않는다.
            if (w == 1 && x1 == lastX2 - 1) {
                continue;
            }

            lastX2 = x2;
            const LinearColor fill = FromArgb(event.color);
            Result<void> added = Result<void>::Success();
            if (w > FlameMergeMaxWidth) {
                added = flush();
                if (added) {
                    added = boxes_.TryPushBack({static_cast<float>(x1), static_cast<float>(w),
                                                trackIndex, depth, Brighter(fill),
                                                FlameBoxKind::Border});
                }

                if (added) {
                    added =
                        boxes_.TryPushBack({static_cast<float>(x1 + 1), static_cast<float>(w - 2),
                                            trackIndex, depth, fill, FlameBoxKind::Inside});
                }
            } else if (merging && event.color == mergeColor && x1 <= mergeX2) {
                mergeX2 = x2;
            } else {
                added = flush();
                merging = true;
                mergeX1 = x1;
                mergeX2 = x2;
                mergeColor = event.color;
            }

            if (added && w > FlameTextMinWidth && layout_ == FlameLayout::Normal) {
                added = AddEventText(event, static_cast<float>(x1), static_cast<float>(w),
                                     trackIndex, depth, fill);
            }

            if (!added) {
                return added;
            }
        }

        auto flushed = flush();
        if (!flushed) {
            return flushed;
        }
    }

    return Result<void>::Success();
}

Result<void> FlameChart::RebuildRulerLabels() noexcept {
    auto ticked = TimeTicks(x_, ticks_);
    if (!ticked) {
        return ticked;
    }

    const double precision = TimeTickPrecision(x_);
    usize used = 0;
    for (const ChartTick& tick : ticks_) {
        if (!tick.major) {
            continue;
        }

        scratch_.Clear();
        auto formatted = FormatChartTime(tick.value, precision, scratch_);
        if (!formatted) {
            return formatted;
        }

        if (used == rulerLabels_.Size()) {
            auto made = MakeValueLabel(scratch_.View());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            auto added = rulerLabels_.TryPushBack(made.Value());
            if (!added) {
                return added;
            }
        } else if (auto shaped = ShapeValueLabel(*rulerLabels_[used], scratch_.View()); !shaped) {
            return shaped;
        }

        // 유효 범위 밖 시각은 붉게(UE)다.
        const bool valid = tick.value >= x_.DataMin() && tick.value < x_.DataMax();
        rulerLabels_[used]->SetColor(valid ? RulerTextColor : RulerInvalidTextColor);
        ++used;
    }

    while (rulerLabels_.Size() > used) {
        (void)rulerLabels_.TryRemoveAt(rulerLabels_.Size() - 1);
    }

    return Result<void>::Success();
}

Result<void> FlameChart::Rebuild() noexcept {
    const Box2<float> plot = PlotBounds();
    x_.SetSize(plot.max.x - plot.min.x);
    if (fitPending_ && x_.Size() > 0) {
        fitPending_ = false;
        x_.Fit();
    }

    ClampScroll();
    boxes_.Clear();
    texts_.Clear();
    visited_ = 0;
    auto rebuilt = RebuildRulerLabels();
    for (usize i = 0; rebuilt && i < tracks_.Size(); ++i) {
        rebuilt = BuildTrack(i);
    }

    viewDirty_ = false;
    return rebuilt;
}

void FlameChart::ViewChanged(bool startPull) noexcept {
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    if (!startPull || pull_) {
        return;
    }

    // XYChart와 같다 — 놓은 뒤 한도 밖이면 프레임마다 당긴다(루트면 바로 끝까지).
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
        Log::Warning(LogFlameChart, "The flame chart scroll limit timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    pull_ = timer.Value();
}

void FlameChart::PullStep() noexcept {
    if (panning_) {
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

Vec2 FlameChart::ComputeDesiredSize(float) const noexcept {
    return FlameChartDefaultSize;
}

Result<void> FlameChart::Arrange(const Geometry& geometry) noexcept {
    const bool resized = !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (viewDirty_ || resized) {
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogFlameChart, "The flame chart could not be rebuilt: {Error}",
                         ErrorCodeName(rebuilt.Error()));
        }
    }

    // 축·스크롤이 바뀌면 고름 자리도 옮긴다(같으면 오버레이를 다시 그리지 않는다).
    UpdateHighlight();
    if (auto placed = highlight_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
        !placed) {
        return placed;
    }

    // 글자 레이블은 트리 밖이다 — 직접 배치한다(그리기 계획을 흔들지 않게).
    const auto place = [&geometry](TextLabel& label, Vec2 at) noexcept {
        return label.Arrange(
            geometry.MakeChild(label.ComputeDesiredSize(1), {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    auto arranged = place(*title_, {textIndent_, 0});
    usize label = 0;
    for (const ChartTick& tick : ticks_) {
        if (!arranged || !tick.major || label >= rulerLabels_.Size()) {
            continue;
        }

        TextLabel& text = *rulerLabels_[label++];
        arranged =
            place(text, {tick.pixel - text.ComputeDesiredSize(1).x * 0.5f, ChartTimeMajorHeight});
    }

    for (usize i = 0; arranged && i < tracks_.Size(); ++i) {
        arranged = place(*tracks_[i]->label, {textIndent_, RowTop(i, 0) - FlameTrackHeaderHeight});
    }

    const float rowHeight = RowHeight();
    for (usize i = 0; arranged && i < texts_.Size(); ++i) {
        const DrawText& text = texts_[i];
        TextLabel& labelRef = *textPool_[text.pool];
        const float height = labelRef.ComputeDesiredSize(1).y;
        arranged =
            place(labelRef, {text.x, RowTop(text.track, text.depth) + (rowHeight - height) * 0.5f});
    }

    return arranged;
}

Result<void> FlameChart::OnPaint(PaintList& list, int32 layer) const noexcept {
    const ThemeColors& theme = list.Theme();
    const Geometry& geometry = GetGeometry();
    const Box2<float> plot = PlotBounds();
    const auto box = [&](float x, float y, float w, float h, LinearColor color) noexcept {
        return list.TryAddBrush(geometry.MakeChild({w, h}, {1, 0, 0, 1, x, y}, {}, {}), Solid(),
                                color, layer);
    };
    auto painted = box(0, 0, geometry.size.x, geometry.size.y, theme.Get(ThemeSlot::Recessed));
    if (painted) {
        painted = box(0, 0, geometry.size.x, FlameRulerHeight, theme.Get(ThemeSlot::Header));
    }

    // 눈금자(UE): 큰 눈금 0.4, 짝수 번째 작은 눈금 0.3, 홀수 0.25. UE처럼 X < 폭인 눈금만 그린다
    // (TimeTicks는 글자 자리를 위해 오른쪽 밖 W + 100까지 낸다).
    const float plotWidth = plot.max.x - plot.min.x;
    for (const ChartTick& tick : ticks_) {
        if (!painted) {
            break;
        }

        if (tick.pixel < 0 || tick.pixel >= plotWidth) {
            continue;
        }

        const LinearColor color = tick.major                            ? RulerMajorColor
                                  : tick.height == ChartTimeMinorHeight ? RulerTenthColor
                                                                        : RulerMinorColor;
        painted = box(tick.pixel, 0, RulerTickWidth, tick.height, color);
    }

    for (const SharedPtr<TextLabel>& label : rulerLabels_) {
        if (painted) {
            painted = label->OnPaint(list, layer);
        }
    }

    if (painted) {
        painted = title_->OnPaint(list, layer);
    }

    if (!painted) {
        return painted;
    }

    auto clipped = list.PushClip(
        geometry.MakeChild(plot.max - plot.min, {1, 0, 0, 1, plot.min.x, plot.min.y}, {}, {}));
    if (!clipped) {
        return clipped;
    }

    const float rowHeight = RowHeight();
    for (usize i = 0; painted && i < tracks_.Size(); ++i) {
        const float top = RowTop(i, 0) - FlameTrackHeaderHeight;
        painted = box(0, top, geometry.size.x, FlameTrackHeaderHeight, theme.Get(ThemeSlot::Panel));
        if (painted) {
            painted = tracks_[i]->label->OnPaint(list, layer);
        }
    }

    for (const FlameDrawBox& drawn : boxes_) {
        if (!painted) {
            break;
        }

        painted =
            box(drawn.x, RowTop(drawn.track, drawn.depth), drawn.width, rowHeight, drawn.color);
    }

    for (const DrawText& text : texts_) {
        if (painted) {
            painted = textPool_[text.pool]->OnPaint(list, layer);
        }
    }

    // 범위 띠와 고름 외곽선은 오버레이 자식(FlameHighlight)이 그린다.
    list.PopClip();
    return painted;
}

Optional<Vec2> FlameChart::Local(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(position);
}

Optional<FlameSelection> FlameChart::HitTest(Vec2 position) const noexcept {
    const Optional<Vec2> local = Local(position);
    const Box2<float> plot = PlotBounds();
    if (!local || local->y < plot.min.y || local->y >= plot.max.y || local->x < 0 ||
        local->x >= plot.max.x) {
        return {};
    }

    const float rowHeight = RowHeight();
    for (usize t = 0; t < tracks_.Size(); ++t) {
        const Track& track = *tracks_[t];
        for (usize depth = 0; depth < track.depths.Size(); ++depth) {
            const float top = RowTop(t, depth);
            if (local->y < top || local->y >= top + rowHeight) {
                continue;
            }

            // 그 화소의 시간 구간 [t0, t1)과 겹치는 첫 구간이다(1 px로 그린 짧은 구간도 맞는다).
            const double pixel = math::Floor(static_cast<double>(local->x));
            const double t0 = x_.FromPixel(pixel);
            const double t1 = x_.FromPixel(pixel + 1);
            const Span<const FlameEvent> events = track.depths[depth];
            for (usize i = FirstEndingAfter(track.maxEnds[depth].View(), t0);
                 i < events.Size() && events[i].start < t1; ++i) {
                if (events[i].end >= t0) {
                    return FlameSelection{t, depth, i};
                }
            }

            return {};
        }
    }

    return {};
}

bool FlameChart::ModifierDown(uint32 user, bool control) const noexcept {
    const Application* app = Application::Find(*this);
    return app && (control ? app->IsControlDown(user) : app->IsShiftDown(user));
}

void FlameChart::Select(const FlameSelection& selection, bool notify) noexcept {
    selected_ = selection;
    UpdateHighlight();
    if (notify) {
        onSelected_.ExecuteIfBound(selection);
    }
}

void FlameChart::SelectRange(double start, double end) noexcept {
    hasRange_ = true;
    rangeStart_ = math::Min(start, end);
    rangeEnd_ = math::Max(start, end);
    UpdateHighlight();
}

void FlameChart::UpdateHighlight() noexcept {
    if (!highlight_) {
        return;
    }

    Optional<Vec2> band{};
    if (hasRange_) {
        band = Vec2{static_cast<float>(x_.ToPixel(rangeStart_)),
                    static_cast<float>(x_.ToPixel(rangeEnd_))};
    }

    Optional<Box2<float>> outline{};
    if (const FlameEvent* event = selected_ ? Event(*selected_) : nullptr) {
        const auto x1 = static_cast<float>(x_.ToPixel(event->start));
        const float x2 = math::Max(x1 + 1, static_cast<float>(x_.ToPixel(event->end)));
        const float y = RowTop(selected_->track, selected_->depth);
        outline = Box2<float>{{x1, y}, {x2, y + RowHeight()}};
    }

    StaticElementCast<FlameHighlight>(*highlight_).Show(PlotBounds(), band, outline);
}

void FlameChart::MoveSelection(int32 dx, int32 dy) noexcept {
    if (!selected_) {
        return;
    }

    const FlameSelection current = *selected_;
    const FlameEvent* event = Event(current);
    if (!event) {
        return;
    }

    FlameSelection next = current;
    const Track& track = *tracks_[current.track];
    if (dx != 0) {
        // 같은 깊이 앞뒤 구간이다.
        if ((dx < 0 && current.index == 0) ||
            (dx > 0 && current.index + 1 >= track.depths[current.depth].Size())) {
            return;
        }

        next.index = dx < 0 ? current.index - 1 : current.index + 1;
    } else {
        // UE STimingView::SelectUp·DownTimingEvent: 위아래 깊이에서 [start, end]와 겹치는(start ≤
        // end' 그리고 end ≥ start') 구간 — ↑는 첫 구간, ↓는 길이가 가장 긴 구간(길이 > 0, 같으면
        // 앞)이다. 겹치는 구간이 없으면 그대로 둔다.
        if ((dy < 0 && current.depth == 0) ||
            (dy > 0 && current.depth + 1 >= track.depths.Size())) {
            return;
        }

        next.depth = dy < 0 ? current.depth - 1 : current.depth + 1;
        const Span<const FlameEvent> events = track.depths[next.depth];
        const usize first = FirstEndingAfter(track.maxEnds[next.depth].View(), event->start);
        bool found = false;
        double longest = 0;
        for (usize i = first; i < events.Size() && events[i].start <= event->end; ++i) {
            if (events[i].end < event->start) {
                continue;
            }

            if (dy < 0) {
                next.index = i;
                found = true;
                break;
            }

            const double duration = events[i].end - events[i].start;
            if (duration > longest) {
                longest = duration;
                next.index = i;
                found = true;
            }
        }

        if (!found) {
            return;
        }
    }

    Select(next, true);
    // 보이는 범위 밖이면 그 구간이 보이게 옮긴다.
    if (const FlameEvent* moved = Event(next);
        moved && (moved->end < x_.Start() || moved->start > x_.End())) {
        x_.Pan(x_.ToPixel((moved->start + moved->end) * 0.5) - x_.Size() * 0.5);
        ViewChanged(true);
    }
}

Result<SharedPtr<Element>> FlameChart::MakeHoverToolTip() noexcept {
    const FlameEvent* event = hovered_ ? Event(*hovered_) : nullptr;
    if (!event) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    // 이름·길이·시작이다(문구는 Loc, 값은 실행 중 값). 툴팁 창 트리 안이라 묶은 레이블이 그 창
    // 언어를 따른다.
    const double duration = event->end - event->start;
    String durationText(allocator_);
    scratch_.Clear();
    auto built = FormatChartTime(
        duration, math::Max(duration * DurationPrecision, ChartTimeMinPrecision), durationText);
    if (built) {
        built = FormatChartTime(event->start, TimeTickPrecision(x_), scratch_);
    }

    const StringView name = EventName(*event);
    Text shownName = name.IsEmpty() ? Text(FlameUnnamedEventText) : Text::FromValue(name);
    auto label = built ? MakePlainLabel(allocator_, shaper_,
                                        FlameEventToolTipText.Format(
                                            {{"Name", shownName},
                                             {"Duration", Text::FromValue(durationText.View())},
                                             {"Start", Text::FromValue(scratch_.View())}}),
                                        fontSize_)
                       : Result<SharedPtr<TextLabel>>::Failure(built.Error());
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto constructed = tip.Value()->Construct({.text = label.Value()});
    if (!constructed) {
        return Result<SharedPtr<Element>>::Failure(constructed.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

void FlameChart::SetHovered(Optional<FlameSelection> hovered) noexcept {
    const bool same =
        hovered.HasValue() == hovered_.HasValue() && (!hovered || *hovered == *hovered_);
    if (same) {
        return;
    }

    hovered_ = hovered;
    // 툴팁 revision을 올려 열린 툴팁을 새 구간으로 바꾼다.
    if (auto reset = SetToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !reset) {
        Log::Warning(LogFlameChart, "The flame chart tooltip could not be updated: {Error}",
                     ErrorCodeName(reset.Error()));
    }
}

PointerReply FlameChart::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = Local(event.position);
    if (!local) {
        return Element::OnPointerEvent(event);
    }

    const Box2<float> plot = PlotBounds();
    const bool inRuler =
        local->y >= 0 && local->y < plot.min.y && local->x >= 0 && local->x < plot.max.x;
    const bool inPlot =
        local->y >= plot.min.y && local->y < plot.max.y && local->x >= 0 && local->x < plot.max.x;
    switch (event.type) {
    case PointerEventType::Wheel:
        if ((!inPlot && !inRuler) || event.wheel == 0) {
            break;
        }

        // UE: 휠 = 가로 확대, Ctrl = 가로 이동, Shift = 세로 스크롤(48 px).
        if (ModifierDown(event.userId, true)) {
            x_.Pan(-static_cast<double>(ScrollStep * event.wheel));
        } else if (ModifierDown(event.userId, false)) {
            scrollY_ -= ScrollStep * event.wheel;
        } else {
            (void)x_.ZoomAt(event.wheel, static_cast<double>(local->x));
        }

        ViewChanged(true);
        return {.handled = true};
    case PointerEventType::Down: {
        if (!inPlot && !inRuler) {
            break;
        }

        const bool control = ModifierDown(event.userId, true);
        const bool shift = ModifierDown(event.userId, false);
        const Optional<FlameSelection> hit = HitTest(event.position);
        if (event.clickCount == 2 && hit && event.button == input::MouseButton::Left) {
            const FlameEvent* target = Event(*hit);
            if (control) {
                SelectRange(target->start, target->end);
                onRangeSelected_.ExecuteIfBound(rangeStart_, rangeEnd_);
            } else {
                FitTo(target->start, target->end);
            }

            return {.handled = true};
        }

        // 눈금자 위·Ctrl+Shift 끌기는 시간 범위 고르기, 그 밖은 고름 + 이동이다(UE).
        if (inRuler || (control && shift)) {
            rangeDragging_ = true;
            rangeAnchor_ = x_.FromPixel(static_cast<double>(local->x));
            SelectRange(rangeAnchor_, rangeAnchor_);
            return {.handled = true, .capture = true};
        }

        if (hit) {
            Select(*hit, true);
        } else if (selected_) {
            selected_.Reset();
            UpdateHighlight();
        }

        panning_ = true;
        dragLast_ = event.position;
        return {.handled = true, .capture = true};
    }
    case PointerEventType::Move:
        if (rangeDragging_) {
            SelectRange(rangeAnchor_, x_.FromPixel(static_cast<double>(local->x)));
            return {.handled = true};
        }

        if (panning_) {
            const Vec2 delta = event.position - dragLast_;
            dragLast_ = event.position;
            x_.Pan(-static_cast<double>(delta.x));
            scrollY_ -= delta.y;
            ViewChanged(false);
            return {.handled = true};
        }

        SetHovered(HitTest(event.position));
        break;
    case PointerEventType::Up:
        if (rangeDragging_) {
            rangeDragging_ = false;
            onRangeSelected_.ExecuteIfBound(rangeStart_, rangeEnd_);
            return {.handled = true, .releaseCapture = true};
        }

        if (panning_) {
            panning_ = false;
            ViewChanged(true);
            return {.handled = true, .releaseCapture = true};
        }

        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void FlameChart::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (panning_) {
        panning_ = false;
        ViewChanged(true);
    }

    rangeDragging_ = false;
    Element::OnPointerCaptureLost(source, user, pointer);
}

void FlameChart::OnMouseLeave(uint32 user) noexcept {
    SetHovered({});
    Element::OnMouseLeave(user);
}

bool FlameChart::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply FlameChart::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    const bool control = key.chord.control;
    switch (pressed) {
    case input::Key::Equals:
    case input::Key::NumpadAdd:
        (void)x_.ZoomBy(KeyZoom);
        ViewChanged(true);
        return KeyReply::Handled();
    case input::Key::Minus:
    case input::Key::NumpadSubtract:
        (void)x_.ZoomBy(1.0 / KeyZoom);
        ViewChanged(true);
        return KeyReply::Handled();
    case input::Key::Home:
        Fit();
        return KeyReply::Handled();
    case input::Key::Left:
    case input::Key::Right:
        // Ctrl+←·→는 보이는 기간 5% 이동(UE), 그 밖은 같은 깊이 이웃 고름(UE).
        if (control) {
            const double pixels = static_cast<double>(x_.Size()) * KeyPanFraction;
            x_.Pan(pressed == input::Key::Left ? -pixels : pixels);
            ViewChanged(true);
        } else if (selected_) {
            MoveSelection(pressed == input::Key::Left ? -1 : 1, 0);
        } else {
            // 고름이 없으면 화살표 초점 이동에 넘긴다(UE는 늘 소비한다 — 개선).
            break;
        }

        return KeyReply::Handled();
    case input::Key::Up:
    case input::Key::Down:
        if (!selected_) {
            break;
        }

        MoveSelection(0, pressed == input::Key::Up ? -1 : 1);
        return KeyReply::Handled();
    case input::Key::Enter:
        // 고른 구간의 시간 범위를 고른다(UE).
        if (const FlameEvent* event = selected_ ? Event(*selected_) : nullptr) {
            SelectRange(event->start, event->end);
            onRangeSelected_.ExecuteIfBound(rangeStart_, rangeEnd_);
            return KeyReply::Handled();
        }

        break;
    case input::Key::F:
        // 고른 범위(없으면 고른 구간)에 맞춘다(UE).
        if (hasRange_) {
            FitTo(rangeStart_, rangeEnd_);
            return KeyReply::Handled();
        }

        if (const FlameEvent* event = selected_ ? Event(*selected_) : nullptr) {
            FitTo(event->start, event->end);
            return KeyReply::Handled();
        }

        break;
    case input::Key::C:
        // Ctrl+C: 고른 구간 이름·길이를 클립보드로(UE).
        if (const FlameEvent* event = selected_ ? Event(*selected_) : nullptr; event && control) {
            scratch_.Clear();
            auto built = scratch_.TryAppend(EventName(*event));
            if (built) {
                built = scratch_.TryAppend(" (");
            }

            if (built) {
                const double duration = event->end - event->start;
                built = FormatChartTime(
                    duration, math::Max(duration * DurationPrecision, ChartTimeMinPrecision),
                    scratch_);
            }

            if (built) {
                built = scratch_.TryAppend(")");
            }

            if (built && platform_.writeClipboardText) {
                built = platform_.writeClipboardText(scratch_.View());
            } else if (built) {
                built = Result<void>::Failure(ErrorCode::Unsupported);
            }

            if (!built) {
                Log::Warning(LogFlameChart, "The selected flame event could not be copied: {Error}",
                             ErrorCodeName(built.Error()));
            }

            return KeyReply::Handled();
        }

        break;
    default:
        break;
    }

    return Element::OnKeyEvent(key);
}

AccessibleRole FlameChart::GetAccessibleRole() const noexcept {
    return AccessibleRole::Group;
}

Text FlameChart::DefaultAccessibleText() const noexcept {
    // 질의 때 서식 Text로 만든다 — 읽는 창의 언어로 풀린다.
    const usize tracks = tracks_.Size();
    const usize events = EventCount();
    Text summary = !titleText_.IsEmpty()
                       ? FlameSummaryText.Format(
                             {{"Title", titleText_}, {"Tracks", tracks}, {"Events", events}})
                       : FlameUntitledSummaryText.Format({{"Tracks", tracks}, {"Events", events}});
    const FlameEvent* event = selected_ ? Event(*selected_) : nullptr;
    const StringView name = event ? EventName(*event) : StringView{};
    if (name.IsEmpty()) {
        return summary;
    }

    return FlameSelectedSummaryText.Format({{"Summary", summary}, {"Name", Text::FromValue(name)}});
}

} // namespace rocks::ui
