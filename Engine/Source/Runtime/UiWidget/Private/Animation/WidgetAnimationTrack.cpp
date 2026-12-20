#include <UiWidget/Animation/WidgetAnimationTrack.h>

namespace rocks::ui {

namespace {

// 보이기 키 값의 최댓값이다(WidgetVisibility 마지막 값).
constexpr float AnimationVisibilityMaximum =
    static_cast<float>(static_cast<uint8>(WidgetVisibility::SelfHitTestInvisible));

// 보이기 키가 모두 Constant 보간이고 값이 WidgetVisibility 정수인지다(53.6.2절 3항).
bool AnimationVisibilityKeysValid(const TangentCurve& curve) noexcept {
    for (const TangentCurveKey& key : curve.Keys()) {
        if (key.interp != CurveInterp::Constant || !math::IsFinite(key.value) || key.value < 0 ||
            key.value > AnimationVisibilityMaximum || math::Floor(key.value) != key.value) {
            return false;
        }
    }

    return true;
}

// 두 속성 트랙이 같은 속성(대상·slot·이름)을 움직이는지다.
bool SameAnimationProperty(const WidgetAnimationTrack& left,
                           const WidgetAnimationTrack& right) noexcept {
    return left.target == right.target && left.slot == right.slot &&
           left.parameter == right.parameter;
}

} // namespace

Result<void> ValidateWidgetAnimationTrack(const WidgetAnimationTrack& track) noexcept {
    if (static_cast<uint8>(track.channel) >= WidgetAnimationChannelCount ||
        track.curve.KeyCount() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool named = IsMaterialChannel(track.channel) || IsPropertyChannel(track.channel);
    if (named == track.parameter.IsNone() || (track.slot && !IsPropertyChannel(track.channel))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (track.channel == WidgetAnimationChannel::Visibility &&
        !AnimationVisibilityKeysValid(track.curve)) {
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
            if (IsPropertyChannel(channel) && IsPropertyChannel(otherChannel)) {
                if (!SameAnimationProperty(track, other)) {
                    continue;
                }

                // 같은 속성에 여백과 색을 섞지 않는다(머티리얼 Scalar·Vector 규칙과 같다).
                if (IsMarginChannel(channel) != IsMarginChannel(otherChannel)) {
                    return Result<void>::Failure(ErrorCode::TypeMismatch);
                }

                if (channel == otherChannel) {
                    return Result<void>::Failure(ErrorCode::AlreadyExists);
                }

                continue;
            }

            if (other.target != track.target ||
                IsMaterialChannel(otherChannel) != IsMaterialChannel(channel) ||
                IsPropertyChannel(otherChannel) || IsPropertyChannel(channel)) {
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
