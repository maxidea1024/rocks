#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/ViewRange.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

TimeScale::TimeScale(Allocator& allocator) noexcept : onChanged_(allocator) {
}

const Interval<double>& TimeScale::Range() const noexcept {
    return range_;
}

Result<void> TimeScale::SetRange(const Interval<double>& range) noexcept {
    if (!range.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ApplyRange(range);
    return Result<void>::Success();
}

void TimeScale::ApplyRange(const Interval<double>& range) noexcept {
    Interval<double> next = ClampViewRange(range);
    if (const double shortest = format_.ShortestStep(); next.Size() < shortest) {
        const double center = next.min + next.Size() * 0.5;
        next = ClampViewRange({center - shortest * 0.5, center + shortest * 0.5});
    }

    if (!(next == range_)) {
        range_ = next;
        onChanged_.Broadcast(TimeScaleChange::Range);
    }
}

void TimeScale::Zoom(double at, double factor) noexcept {
    ApplyRange(ZoomViewRange(range_, at, factor));
}

void TimeScale::Pan(double seconds) noexcept {
    ApplyRange(PanViewRange(range_, seconds));
}

Result<void> TimeScale::SetFormat(const TimeFormat& format) noexcept {
    if (!format.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(format == format_)) {
        format_ = format;
        onChanged_.Broadcast(TimeScaleChange::Format);
        // 한 프레임이 길어졌으면 보이는 범위도 늘어난다.
        ApplyRange(range_);
    }

    return Result<void>::Success();
}

const TimeFormat& TimeScale::Format() const noexcept {
    return format_;
}

void TimeScale::SetWholeFrames(bool whole) noexcept {
    if (whole != wholeFrames_) {
        wholeFrames_ = whole;
        onChanged_.Broadcast(TimeScaleChange::Format);
    }
}

bool TimeScale::WholeFrames() const noexcept {
    return wholeFrames_;
}

double TimeScale::Snap(double time) const noexcept {
    return wholeFrames_ ? format_.SnapToFrame(time) : time;
}

double TimeScale::CurrentTime() const noexcept {
    return currentTime_;
}

void TimeScale::SetCurrentTime(double time, bool evaluated) noexcept {
    if (!math::IsFinite(time) || (time == currentTime_ && evaluated == evaluated_)) {
        return;
    }

    currentTime_ = time;
    evaluated_ = evaluated;
    onChanged_.Broadcast(TimeScaleChange::CurrentTime);
}

bool TimeScale::IsEvaluated() const noexcept {
    return evaluated_;
}

Result<void> TimeScale::SetMark(Optional<Interval<double>>& mark,
                                const Optional<Interval<double>>& range,
                                TimeScaleChange change) noexcept {
    if (range && !range->IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool had = static_cast<bool>(mark);
    if (had != static_cast<bool>(range) || (had && !(*mark == *range))) {
        mark = range;
        onChanged_.Broadcast(change);
    }

    return Result<void>::Success();
}

Result<void> TimeScale::SetPlayRange(Optional<Interval<double>> range) noexcept {
    return SetMark(playRange_, range, TimeScaleChange::PlayRange);
}

const Optional<Interval<double>>& TimeScale::PlayRange() const noexcept {
    return playRange_;
}

Result<void> TimeScale::SetSelectionRange(Optional<Interval<double>> range) noexcept {
    return SetMark(selectionRange_, range, TimeScaleChange::SelectionRange);
}

const Optional<Interval<double>>& TimeScale::SelectionRange() const noexcept {
    return selectionRange_;
}

Result<DelegateHandle> TimeScale::AddOnChanged(ChangedHandler&& handler) noexcept {
    return onChanged_.TryAdd(Move(handler));
}

void TimeScale::RemoveOnChanged(DelegateHandle handle) noexcept {
    (void)onChanged_.Remove(handle);
}

} // namespace rocks::ui
