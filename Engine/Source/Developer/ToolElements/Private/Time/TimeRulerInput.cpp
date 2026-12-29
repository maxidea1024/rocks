#include "TimeNavigation.h"
#include "TimePixels.h"

#include <ToolElements/Editing/LabelPool.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeIcons.h>
#include <ToolElements/Time/TimeRuler.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 시간 눈금 줄의 입력이다(Docs/Design/UiToolkit 53.12.8절 — UE FSequencerTimeSliderController).

namespace rocks::ui {

namespace {

constexpr LogCategory LogTimeRulerInput{"ToolElements.Time"};
// 재생 위치 손잡이 밖으로 잡을 수 있는 여유다(UE).
constexpr float PlayheadHitMargin = 4;
// 프레임이 없는 시간에서 방향키가 옮기는 비율이다(보이는 폭).
constexpr double ArrowStepFraction = 0.01;

constexpr TextLiteral MovePlayRangeText =
    Loc("ToolElements.TimeRuler.MovePlayRange", "Change Play Range",
        {.note = "Undo entry of the timeline ruler."});
constexpr TextLiteral MoveSelectionRangeText =
    Loc("ToolElements.TimeRuler.MoveSelectionRange", "Change Selection Range",
        {.note = "Undo entry of the timeline ruler."});

} // namespace

TimeRulerPart TimeRuler::HitTest(Vec2 position) const noexcept {
    const Optional<Vec2> local = LocalPoint(*this, position);
    const Vec2 size = GetGeometry().size;
    if (!scale_ || size.x <= 0 || !local || local->x < 0 || local->y < 0 || local->x > size.x ||
        local->y > size.y) {
        return TimeRulerPart::None;
    }

    return PartAt(local->x);
}

TimeRulerPart TimeRuler::PartAt(float x) const noexcept {
    const TimePixels pixels(*scale_, GetGeometry().size.x);
    const float playhead = pixels.X(scale_->CurrentTime());
    if (math::Abs(x - playhead) <= icons::PlayheadHandleSize.x * 0.5f + PlayheadHitMargin) {
        return TimeRulerPart::Playhead;
    }

    // 꺾쇠는 범위 안쪽으로 그린다. 끝을 처음보다 먼저 본다(UE).
    const auto atStart = [&](const Interval<double>& range) noexcept {
        const float from = x - pixels.X(range.min);
        return from >= -TimeRangeBracketMargin &&
               from <= TimeRangeBracketWidth + TimeRangeBracketMargin;
    };
    const auto atEnd = [&](const Interval<double>& range) noexcept {
        const float from = pixels.X(range.max) - x;
        return from >= -TimeRangeBracketMargin &&
               from <= TimeRangeBracketWidth + TimeRangeBracketMargin;
    };
    if (const Optional<Interval<double>>& selection = scale_->SelectionRange()) {
        if (atEnd(*selection)) {
            return TimeRulerPart::SelectionEnd;
        }

        if (atStart(*selection)) {
            return TimeRulerPart::SelectionStart;
        }
    }

    if (const Optional<Interval<double>>& play = scale_->PlayRange(); play && !playRangeLocked_) {
        if (atEnd(*play)) {
            return TimeRulerPart::PlayEnd;
        }

        if (atStart(*play)) {
            return TimeRulerPart::PlayStart;
        }
    }

    return TimeRulerPart::Ruler;
}

bool TimeRuler::IsScrubbing() const noexcept {
    return gesture_ == Gesture::Scrub;
}

PointerReply TimeRuler::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, event.position);
    const float width = GetGeometry().size.x;
    if (!scale_ || !local || width <= 0) {
        return Element::OnPointerEvent(event);
    }

    // 끌기를 시작한 포인터만 그 끌기를 잇고 끝낸다.
    if (gesture_ != Gesture::None && event.type != PointerEventType::Wheel &&
        !grip_.IsFrom(event)) {
        return {.handled = true};
    }

    switch (event.type) {
    case PointerEventType::Wheel:
        if (TimeNavigation::Wheel(*scale_, local->x, width, event.wheel,
                                  ModifiersOf(*this, event.userId))) {
            return {.handled = true};
        }

        break;
    case PointerEventType::Down:
        return OnPress(event, *local);
    case PointerEventType::Move:
        return OnMove(event, *local);
    case PointerEventType::Up:
        return OnRelease(event, *local);
    case PointerEventType::Cancel:
        CancelGesture();
        break;
    }

    return Element::OnPointerEvent(event);
}

PointerReply TimeRuler::OnPress(const PointerEvent& event, Vec2 local) noexcept {
    // 이미 누르고 있으면 다른 단추는 무시한다.
    if (gesture_ != Gesture::None) {
        return {.handled = true};
    }

    // 고른 것을 고치는 글자 칸이 선택이 바뀌기 전에 확정하게 초점을 먼저 받는다.
    TakePointerFocus(*this, event.userId);
    grip_ = PointerGrip::Of(event);

    switch (event.button) {
    case input::MouseButton::Left:
        part_ = PartAt(local.x);
        gesture_ = Gesture::Press;
        break;
    case input::MouseButton::Middle:
        part_ = TimeRulerPart::Ruler;
        gesture_ = Gesture::Press;
        break;
    case input::MouseButton::Right:
        gesture_ = Gesture::Navigate;
        navigation_->Press(local.x);
        break;
    default:
        return Element::OnPointerEvent(event);
    }

    button_ = event.button;
    pressX_ = local.x;
    dragX_ = local.x;
    pressTime_ = TimePixels(*scale_, GetGeometry().size.x).TimeAt(local.x);
    startTime_ = scale_->CurrentTime();
    startEvaluated_ = scale_->IsEvaluated();
    return {.handled = true, .capture = true};
}

void TimeRuler::StartDrag(bool zoomRange) noexcept {
    const bool range = part_ != TimeRulerPart::Ruler && part_ != TimeRulerPart::Playhead;
    if (range || zoomRange) {
        // 범위와 확대는 문턱을 넘어야 시작한다. 클릭하다 조금 흔들려도 바뀌지 않는다.
        if (math::Abs(dragX_ - pressX_) < PointerDragThreshold) {
            return;
        }

        if (!range) {
            gesture_ = Gesture::ZoomRange;
            return;
        }

        const Optional<Interval<double>>& now =
            IsPlayRangePart() ? scale_->PlayRange() : scale_->SelectionRange();
        if (!now) {
            // 누르고 있는 동안 밖에서 범위를 지웠다.
            part_ = TimeRulerPart::Ruler;
            return;
        }

        startRange_ = *now;
        gesture_ = Gesture::Range;
        if (listener_) {
            listener_->BeginEdit(IsPlayRangePart() ? Text(MovePlayRangeText)
                                                   : Text(MoveSelectionRangeText));
        }

        return;
    }

    if (dragX_ != pressX_) {
        gesture_ = Gesture::Scrub;
    }
}

PointerReply TimeRuler::OnMove(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None) {
        return Element::OnPointerEvent(event);
    }

    const ModifierKeys keys = ModifiersOf(*this, event.userId);
    dragX_ = local.x;
    if (gesture_ == Gesture::Press) {
        StartDrag(keys.control && button_ == input::MouseButton::Left);
    }

    switch (gesture_) {
    case Gesture::Scrub:
        Scrub(ScrubTimeAt(local.x), EditChange::Interactive);
        break;
    case Gesture::Range:
        MoveRange(local.x, keys.shift);
        break;
    case Gesture::ZoomRange:
        InvalidatePaint();
        break;
    case Gesture::Navigate:
        navigation_->Move(*scale_, local.x, GetGeometry().size.x, keys);
        break;
    default:
        break;
    }

    return {.handled = true};
}

PointerReply TimeRuler::OnRelease(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None || event.button != button_) {
        return Element::OnPointerEvent(event);
    }

    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    switch (ended) {
    case Gesture::Press:
    case Gesture::Scrub:
        Scrub(ScrubTimeAt(local.x), EditChange::Final);
        break;
    case Gesture::Range: {
        MoveRange(local.x, ModifiersOf(*this, event.userId).shift);
        const Optional<Interval<double>>& last =
            IsPlayRangePart() ? scale_->PlayRange() : scale_->SelectionRange();
        WriteRange(last ? *last : startRange_, EditChange::Final);
        if (listener_) {
            // 제자리로 돌려놓았으면 바뀐 것이 없다.
            listener_->EndEdit(last && !(*last == startRange_));
        }

        break;
    }
    case Gesture::ZoomRange:
        FinishZoomRange(local.x);
        break;
    case Gesture::Navigate:
        if (navigation_->Release()) {
            onRightClick_.ExecuteIfBound(event, pressTime_);
        }

        break;
    case Gesture::None:
        break;
    }

    InvalidatePaint();
    return {.handled = true, .releaseCapture = true};
}

double TimeRuler::ScrubTimeAt(float x) const noexcept {
    const Interval<double>& range = scale_->Range();
    const double raw = range.Clamp(TimePixels(*scale_, GetGeometry().size.x).TimeAt(x));
    double time = scale_->Snap(raw);
    // 맞춘 프레임이 화면 밖이면 안쪽 프레임이다.
    if (time != raw) {
        const double step = scale_->Format().ShortestStep();
        time = time < range.min ? time + step : time > range.max ? time - step : time;
    }

    return time;
}

void TimeRuler::Scrub(double time, EditChange change) noexcept {
    const bool evaluate = button_ != input::MouseButton::Middle;
    scale_->SetCurrentTime(time, evaluate);
    onScrub_.ExecuteIfBound(time, change, evaluate);
}

bool TimeRuler::IsPlayRangePart() const noexcept {
    return part_ == TimeRulerPart::PlayStart || part_ == TimeRulerPart::PlayEnd;
}

void TimeRuler::WriteRange(const Interval<double>& range, EditChange change) noexcept {
    const bool play = IsPlayRangePart();
    if (auto set = play ? scale_->SetPlayRange(range) : scale_->SetSelectionRange(range); !set) {
        Log::Warning(LogTimeRulerInput, "The dragged time range is not usable: {Error}",
                     ErrorCodeName(set.Error()));
        return;
    }

    (play ? onPlayRange_ : onSelectionRange_).ExecuteIfBound(range, change);
}

void TimeRuler::MoveRange(float x, bool whole) noexcept {
    // 처음 값에 전체 이동량을 더한다(53.12.4절 규칙 2).
    const double moved = TimePixels(*scale_, GetGeometry().size.x).TimeAt(x) - pressTime_;
    const bool start = part_ == TimeRulerPart::PlayStart || part_ == TimeRulerPart::SelectionStart;
    Interval<double> range = startRange_;
    const double shortest = scale_->Format().ShortestStep();
    if (whole) {
        // 잡은 끝을 맞추고 길이는 지킨다.
        const double edge = start ? range.min : range.max;
        const double offset = scale_->Snap(edge + moved) - edge;
        range = {range.min + offset, range.max + offset};
    } else if (start) {
        range.min = math::Min(scale_->Snap(range.min + moved), range.max - shortest);
    } else {
        range.max = math::Max(scale_->Snap(range.max + moved), range.min + shortest);
    }

    WriteRange(range, EditChange::Interactive);
}

void TimeRuler::FinishZoomRange(float x) noexcept {
    const double end = TimePixels(*scale_, GetGeometry().size.x).TimeAt(x);
    if (end > pressTime_) {
        // 되돌아갈 자리를 못 남겨도 확대는 한다.
        if (auto kept = zoomedFrom_.TryPushBack(scale_->Range()); !kept) {
            Log::Warning(LogTimeRulerInput, "The previous time range could not be kept: {Error}",
                         ErrorCodeName(kept.Error()));
        }

        (void)scale_->SetRange({pressTime_, end});
        return;
    }

    if (!zoomedFrom_.IsEmpty()) {
        const Interval<double> before = zoomedFrom_[zoomedFrom_.Size() - 1];
        (void)zoomedFrom_.TryRemoveAt(zoomedFrom_.Size() - 1);
        (void)scale_->SetRange(before);
    }
}

void TimeRuler::CancelGesture() noexcept {
    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    switch (ended) {
    case Gesture::Scrub: {
        // 화면을 옮긴 긁기만 화면을 되돌린다.
        const bool hasEvaluated = button_ != input::MouseButton::Middle;
        scale_->SetCurrentTime(startTime_, hasEvaluated || startEvaluated_);
        onScrub_.ExecuteIfBound(startTime_, EditChange::Final, hasEvaluated);
        break;
    }
    case Gesture::Range:
        WriteRange(startRange_, EditChange::Final);
        if (listener_) {
            listener_->EndEdit(false);
        }

        break;
    case Gesture::Navigate:
        navigation_->Cancel();
        break;
    default:
        break;
    }

    if (ended != Gesture::None) {
        InvalidatePaint();
    }
}

void TimeRuler::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (grip_.Is(source, user, pointer)) {
        CancelGesture();
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

input::MouseCursor TimeRuler::QueryMouseCursor(Vec2 position) const noexcept {
    if (gesture_ == Gesture::Scrub || gesture_ == Gesture::Range) {
        return input::MouseCursor::ResizeHorizontal;
    }

    if (gesture_ == Gesture::None) {
        const TimeRulerPart part = HitTest(position);
        if (part != TimeRulerPart::None && part != TimeRulerPart::Ruler &&
            part != TimeRulerPart::Playhead) {
            return input::MouseCursor::ResizeHorizontal;
        }
    }

    return Element::QueryMouseCursor(position);
}

bool TimeRuler::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply TimeRuler::OnKeyEvent(const KeyEvent& key) noexcept {
    if (!scale_ || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    if (gesture_ != Gesture::None) {
        // 끄는 동안 다른 키는 받지 않는다(받은 것으로 해 밖의 단축키도 막는다).
        if (pressed == input::Key::Escape) {
            CancelGesture();
        }

        return KeyReply::Handled();
    }

    // 수정 키를 함께 누른 것은 단축키다. 기본 처리에 맡기면 화살표가 창의 단축키보다 먼저 초점을
    // 옮긴다.
    const ModifierKeys keys = ModifiersOf(*this, key.user);
    if (!handlesPlayheadKeys_ || keys.shift || keys.control || keys.alt) {
        return KeyReply::Unhandled();
    }

    const Interval<double> ends = scale_->PlayRange() ? *scale_->PlayRange() : scale_->Range();
    const TimeFormat& format = scale_->Format();
    const double step =
        format.rate ? format.ShortestStep() : scale_->Range().Size() * ArrowStepFraction;
    double time = scale_->CurrentTime();
    switch (pressed) {
    case input::Key::Left:
        time -= step;
        break;
    case input::Key::Right:
        time += step;
        break;
    case input::Key::Home:
        time = ends.min;
        break;
    case input::Key::End:
        // 재생 범위의 끝은 마지막 프레임 다음이다(UE).
        time = scale_->PlayRange() && format.rate ? ends.max - step : ends.max;
        break;
    default:
        return KeyReply::Unhandled();
    }

    button_ = input::MouseButton::Left;
    Scrub(scale_->Snap(time), EditChange::Final);
    return KeyReply::Handled();
}

} // namespace rocks::ui
