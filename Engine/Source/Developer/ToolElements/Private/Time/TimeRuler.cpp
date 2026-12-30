#include "TimeNavigation.h"
#include "TimePaint.h"
#include "TimeTickLayout.h"

#include <ToolElements/Editing/LabelPool.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeRuler.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTimeRuler{"ToolElements.Time"};
// 눈금 높이와 글자 자리다(UE DrawLinearTicks).
constexpr float MajorTickHeight = 9;
constexpr float HalfTickHeight = 6;
constexpr float MinorTickHeight = 2;
constexpr float TickLabelGap = 5;
constexpr float TickLabelBottom = 1;
constexpr float TickAlpha = 0.8f;
constexpr float BracketThickness = 1;
// 선택 범위를 덮는 색과 확대할 범위를 덮는 색의 불투명도다.
constexpr float SelectionFillAlpha = 0.05f;
constexpr float ZoomFillAlpha = 0.3f;

constexpr TextLiteral TimeRulerSummaryText =
    Loc("ToolElements.TimeRuler.Summary", "Time ruler, {Time}",
        {.note = "Screen reader name of the timeline ruler; Time is the current time."});

} // namespace

TimeRuler::TimeRuler(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), ticks_(allocator),
      scratch_(allocator), zoomedFrom_(allocator) {
    SetClipToBounds(true);
}

TimeRuler::~TimeRuler() noexcept {
    if (scale_) {
        scale_->RemoveOnChanged(handle_);
    }
}

Result<void> TimeRuler::Initialize(const Args& args) noexcept {
    if (scale_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.scale || !shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto labels = UniquePtr<LabelPool>::TryMake(allocator_, allocator_);
    auto navigation = UniquePtr<TimeNavigation>::TryMake(allocator_);
    auto probe = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto playhead = SharedPtr<PlayheadOverlay>::TryMake(allocator_, allocator_);
    if (!labels || !navigation || !probe || !playhead) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = playhead.Value()->Initialize(
        {.scale = args.scale, .handleShaper = shaper_, .fontSize = args.fontSize});
    if (ready) {
        ready = TryAddChild(playhead.Value());
    }

    if (!ready) {
        return ready;
    }

    auto added = args.scale->AddOnChanged(
        TimeScale::ChangedHandler::CreateRaw(this, &TimeRuler::OnScaleChanged));
    if (!added) {
        (void)RemoveChild(*playhead.Value());
        return Result<void>::Failure(added.Error());
    }

    labels_ = Move(labels.Value());
    navigation_ = Move(navigation.Value());
    probe_ = probe.Value();
    playhead_ = playhead.Value();
    scale_ = args.scale;
    handle_ = added.Value();
    listener_ = args.listener;
    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    return Result<void>::Success();
}

void TimeRuler::SetOnScrub(ScrubHandler&& handler) noexcept {
    onScrub_ = Move(handler);
}

void TimeRuler::SetOnPlayRangeChanged(RangeHandler&& handler) noexcept {
    onPlayRange_ = Move(handler);
}

void TimeRuler::SetOnSelectionRangeChanged(RangeHandler&& handler) noexcept {
    onSelectionRange_ = Move(handler);
}

void TimeRuler::SetOnRightClick(ClickHandler&& handler) noexcept {
    onRightClick_ = Move(handler);
}

void TimeRuler::SetPlayRangeLocked(bool locked) noexcept {
    playRangeLocked_ = locked;
}

void TimeRuler::SetHandlesPlayheadKeys(bool handles) noexcept {
    handlesPlayheadKeys_ = handles;
}

Span<const TimeTick> TimeRuler::Ticks() const noexcept {
    return ticks_.View();
}

void TimeRuler::OnScaleChanged(TimeScaleChange change) noexcept {
    // 현재 시간은 재생 위치 자식이 그린다.
    if (change == TimeScaleChange::CurrentTime) {
        return;
    }

    if (change == TimeScaleChange::Range || change == TimeScaleChange::Format) {
        dirty_ = true;
        InvalidateArrangement();
    }

    InvalidatePaint();
}

void TimeRuler::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    dirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

Result<void> TimeRuler::Rebuild() noexcept {
    const Vec2 size = GetGeometry().size;
    const TimePixels pixels(*scale_, size.x);
    labels_->Begin();
    auto step = MeasureTimeTickStep(scale_->Format(), scale_->Range(), pixels.width, *shaper_,
                                    fontSize_, *probe_, scratch_);
    auto built = step ? BuildTimeTicks(scale_->Range(), step.Value(), ticks_)
                      : Result<void>::Failure(step.Error());
    for (const TimeTick& tick : ticks_) {
        if (!built || !tick.major) {
            continue;
        }

        scratch_.Clear();
        built = FormatTime(scale_->Format(), tick.time, step.Value().major, scratch_);
        if (built) {
            built = labels_->Add(
                *shaper_, scratch_.View(), fontSize_, ColorRef::FromTheme(ThemeSlot::Foreground),
                {pixels.X(tick.time) + TickLabelGap, size.y - TickLabelBottom}, {0, 1});
        }
    }

    labels_->End();
    return built;
}

Vec2 TimeRuler::ComputeDesiredSize(float) const noexcept {
    return TimeRulerDefaultSize;
}

Result<void> TimeRuler::Arrange(const Geometry& geometry) noexcept {
    dirty_ = dirty_ || !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!scale_) {
        return Result<void>::Success();
    }

    if (dirty_) {
        dirty_ = false;
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogTimeRuler, "The time ruler could not be rebuilt: {Error}",
                         ErrorCodeName(rebuilt.Error()));
        }
    }

    auto arranged = labels_->Arrange(geometry);
    return arranged ? playhead_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                    : Move(arranged);
}

Result<void> TimeRuler::PaintTicks(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const TimePixels pixels(*scale_, geometry.size.x);
    const LinearColor ink = WithAlpha(list.Theme().Get(ThemeSlot::Foreground), TickAlpha);
    for (const TimeTick& tick : ticks_) {
        const float x = math::Round(pixels.X(tick.time));
        const float height = tick.major  ? MajorTickHeight
                             : tick.half ? HalfTickHeight
                                         : MinorTickHeight;
        if (auto painted =
                PaintSolid(list, geometry,
                           {{x, geometry.size.y - height}, {x + 1, geometry.size.y}}, ink, layer);
            !painted) {
            return painted;
        }
    }

    return labels_->Paint(list, layer);
}

Result<void> TimeRuler::PaintBrackets(PaintList& list, const Interval<double>& range,
                                      LinearColor start, LinearColor end,
                                      int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const TimePixels pixels(*scale_, geometry.size.x);
    const float height = geometry.size.y;
    const auto paint = [&](float edge, float inward, LinearColor color) noexcept {
        // 세로선 하나와 안쪽을 가리키는 위아래 짧은 선 둘이다.
        const float line = inward > 0 ? edge : edge - BracketThickness;
        const float low = inward > 0 ? edge : edge - TimeRangeBracketWidth;
        const float high = inward > 0 ? edge + TimeRangeBracketWidth : edge;
        auto painted = PaintSolid(list, geometry, {{line, 0}, {line + BracketThickness, height}},
                                  color, layer);
        if (painted) {
            painted =
                PaintSolid(list, geometry, {{low, 0}, {high, BracketThickness}}, color, layer);
        }

        return painted
                   ? PaintSolid(list, geometry, {{low, height - BracketThickness}, {high, height}},
                                color, layer)
                   : Move(painted);
    };
    auto painted = paint(math::Round(pixels.X(range.min)), 1, start);
    return painted ? paint(math::Round(pixels.X(range.max)), -1, end) : Move(painted);
}

Result<void> TimeRuler::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const ThemeColors& theme = list.Theme();
    auto painted =
        PaintSolid(list, geometry, {{0, 0}, geometry.size}, theme.Get(ThemeSlot::Header), layer);
    if (!painted || !scale_ || geometry.size.x <= 0) {
        return painted;
    }

    painted = PaintTicks(list, layer);
    if (painted) {
        painted = PaintOutsidePlayRange(list, geometry, *scale_, layer);
    }

    if (painted && scale_->PlayRange()) {
        painted = PaintBrackets(list, *scale_->PlayRange(), theme.Get(ThemeSlot::AccentGreen),
                                theme.Get(ThemeSlot::AccentRed), layer);
    }

    const TimePixels pixels(*scale_, geometry.size.x);
    const LinearColor primary = theme.Get(ThemeSlot::Primary);
    if (const Optional<Interval<double>>& selection = scale_->SelectionRange();
        painted && selection) {
        painted =
            PaintSolid(list, geometry,
                       {{pixels.X(selection->min), 0}, {pixels.X(selection->max), geometry.size.y}},
                       WithAlpha(primary, SelectionFillAlpha), layer);
        if (painted) {
            painted = PaintBrackets(list, *selection, primary, primary, layer);
        }
    }

    if (painted && gesture_ == Gesture::ZoomRange) {
        const float from = pixels.X(pressTime_);
        // 왼쪽으로 끌면 앞 범위로 돌아간다. 흐린 색으로 구별한다.
        const LinearColor fill = dragX_ > from ? primary : theme.Get(ThemeSlot::Foreground);
        painted =
            PaintSolid(list, geometry,
                       {{math::Min(from, dragX_), 0}, {math::Max(from, dragX_), geometry.size.y}},
                       WithAlpha(fill, ZoomFillAlpha), layer);
    }

    return painted;
}

AccessibleRole TimeRuler::GetAccessibleRole() const noexcept {
    return AccessibleRole::Slider;
}

Text TimeRuler::DefaultAccessibleText() const noexcept {
    return TimeRulerSummaryText.Format(
        {{"Time", Text::FromValue(playhead_ ? playhead_->TimeText() : StringView{})}});
}

} // namespace rocks::ui
