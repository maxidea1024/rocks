#include <UiWidget/Animation/WidgetAnimation.h>

namespace rocks::ui {

WidgetAnimation::WidgetAnimation(Allocator& allocator) noexcept
    : tracks_(allocator), events_(allocator) {
}

Result<void> WidgetAnimation::AddEventKey(float time, Guid function) noexcept {
    if (!math::IsFinite(time) || time < 0 || function == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 시각 키 뒤에 넣는다(넣은 순서 유지).
    usize index = events_.Size();
    while (index > 0 && events_[index - 1].time > time) {
        --index;
    }

    return events_.TryInsert(WidgetAnimationEventKey{time, function}, index);
}

Result<void> WidgetAnimation::RemoveEventKey(usize index) noexcept {
    if (index >= events_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return events_.TryRemoveAt(index);
}

Span<const WidgetAnimationEventKey> WidgetAnimation::EventKeys() const noexcept {
    return events_.View();
}

void WidgetAnimation::SetEventDirections(bool forward, bool backward) noexcept {
    eventsForward_ = forward;
    eventsBackward_ = backward;
}

bool WidgetAnimation::FiresEventsForward() const noexcept {
    return eventsForward_;
}

bool WidgetAnimation::FiresEventsBackward() const noexcept {
    return eventsBackward_;
}

Result<void> WidgetAnimation::SetDuration(float seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    duration_ = seconds;
    return Result<void>::Success();
}

float WidgetAnimation::Duration() const noexcept {
    return duration_;
}

Result<void> WidgetAnimation::SetClock(WidgetAnimationClock clock) noexcept {
    if (static_cast<uint8>(clock) >= UiClockCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    clock_ = clock;
    return Result<void>::Success();
}

WidgetAnimationClock WidgetAnimation::Clock() const noexcept {
    return clock_;
}

Span<const WidgetAnimationTrack> WidgetAnimation::Tracks() const noexcept {
    return tracks_.View();
}

Result<void> WidgetAnimation::SetTrack(Guid target, WidgetAnimationChannel channel,
                                       const TangentCurve& curve) noexcept {
    if (static_cast<uint8>(channel) >= WidgetTransformChannelCount &&
        channel != WidgetAnimationChannel::Visibility) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return StoreTrack(target, channel, Name{}, curve);
}

Result<void> WidgetAnimation::SetMaterialTrack(Guid target, WidgetAnimationChannel channel,
                                               Name parameter, const TangentCurve& curve) noexcept {
    if (!IsMaterialChannel(channel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 대상·파라미터에 Scalar와 Vector를 섞지 않는다(41.13절 3항).
    const bool vector = channel != WidgetAnimationChannel::MaterialScalar;
    for (const auto& track : tracks_) {
        const auto other = static_cast<WidgetAnimationChannel>(track.channel);
        if (track.target == target && track.parameter == parameter && IsMaterialChannel(other) &&
            (other != WidgetAnimationChannel::MaterialScalar) != vector) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return StoreTrack(target, channel, parameter, curve);
}

Result<void> WidgetAnimation::SetPropertyTrack(Guid target, bool slot,
                                               WidgetAnimationChannel channel, Name property,
                                               const TangentCurve& curve) noexcept {
    if (!IsPropertyChannel(channel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 속성에 여백과 색을 섞지 않는다(53.6.2절 2항).
    for (const auto& track : tracks_) {
        const auto other = static_cast<WidgetAnimationChannel>(track.channel);
        if (track.target == target && track.slot == slot && track.parameter == property &&
            IsPropertyChannel(other) && IsMarginChannel(other) != IsMarginChannel(channel)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return StoreTrack(target, channel, property, curve, slot);
}

Result<void> WidgetAnimation::StoreTrack(Guid target, WidgetAnimationChannel channel,
                                         Name parameter, const TangentCurve& curve,
                                         bool slot) noexcept {
    WidgetAnimationTrack track(tracks_.GetAllocator());
    track.target = target;
    track.channel = channel;
    track.parameter = parameter;
    track.slot = slot;
    if (auto copied = track.curve.TryCopyFrom(curve); !copied) {
        return copied;
    }

    if (auto valid = ValidateWidgetAnimationTrack(track); !valid) {
        return valid;
    }

    for (auto& existing : tracks_) {
        if (existing.target == target && existing.channel == track.channel &&
            existing.parameter == parameter && existing.slot == slot) {
            return existing.curve.TryCopyFrom(curve);
        }
    }

    return tracks_.TryPushBack(Move(track));
}

} // namespace rocks::ui
