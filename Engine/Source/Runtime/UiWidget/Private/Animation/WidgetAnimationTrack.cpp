#include <UiWidget/Animation/WidgetAnimationTrack.h>

namespace rocks::ui {

Result<void> ValidateWidgetAnimationTrack(const WidgetAnimationTrack& track) noexcept {
    if (track.channel >= WidgetAnimationChannelCount || track.curve.KeyCount() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool material = IsMaterialChannel(static_cast<WidgetAnimationChannel>(track.channel));
    if (material == track.parameter.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> ValidateWidgetAnimationTracks(Span<const WidgetAnimationTrack> tracks) noexcept {
    for (usize index = 0; index < tracks.Size(); ++index) {
        const WidgetAnimationTrack& track = tracks[index];
        if (auto valid = ValidateWidgetAnimationTrack(track); !valid) {
            return valid;
        }

        const auto channel = static_cast<WidgetAnimationChannel>(track.channel);
        for (usize prior = 0; prior < index; ++prior) {
            const WidgetAnimationTrack& other = tracks[prior];
            const auto otherChannel = static_cast<WidgetAnimationChannel>(other.channel);
            if (other.target != track.target ||
                IsMaterialChannel(otherChannel) != IsMaterialChannel(channel)) {
                continue;
            }

            if (!IsMaterialChannel(channel)) {
                if (otherChannel == channel) {
                    return Result<void>::Failure(ErrorCode::AlreadyExists);
                }

                continue;
            }

            if (other.parameter != track.parameter) {
                continue;
            }

            const bool vector = channel != WidgetAnimationChannel::MaterialScalar;
            const bool otherVector = otherChannel != WidgetAnimationChannel::MaterialScalar;
            if (vector != otherVector) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (MaterialChannelComponent(channel) == MaterialChannelComponent(otherChannel)) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
