#include "AnimationSyncPlayer.h"

#include "AnimationGraphUnit.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {
namespace animation_sync_player {

// 이보다 가까운 두 비율은 같은 자리다. 비율과 시간을 오가며 생긴 반올림이다.
constexpr double SameRatio = 1.0e-9;

bool IsReversed(const AnimationBlendData& data, uint32 sample) noexcept {
    const AnimationBlendSample& value = data.samples[sample];
    return static_cast<double>(value.rateScale) * data.clips[value.clip].data->rateScale < 0.0;
}

double LengthOf(const AnimationBlendData& data, uint32 sample) noexcept {
    return data.clips[data.samples[sample].clip].data->playLength;
}

bool HasMarkers(const AnimationBlendData& data,
                const AnimationBlendSamplePlayback& playback) noexcept {
    return playback.isMoving && playback.weight > ZeroAnimationBlendWeight &&
           data.markers.IsUsable() &&
           data.markers.tracks[data.samples[playback.sample].clip].count > 0;
}

} // namespace animation_sync_player

AnimationSyncPlayer::AnimationSyncPlayer(const AnimationPlaybackRecord& playback,
                                         double deltaSeconds) noexcept
    : clip_(playback.clip), blend_(playback.blend), unit_(playback.unit),
      data_(&playback.unit->Binding().Data()), deltaSeconds_(deltaSeconds) {
    ROCKS_ASSERT((clip_ != nullptr) != (blend_ != nullptr));
}

void AnimationSyncPlayer::Begin() noexcept {
    if (clip_ != nullptr) {
        clip_->BeginAdvance(*data_);
        clipData_ = data_->clips[clip_->Clip()].data.Get();
        return;
    }

    blendData_ = data_->blends[blend_->Blend()].Get();
    blend_->BeginAdvance(*blendData_, deltaSeconds_);
    const AnimationBlendPlayer& player = blend_->Player();
    if (!blend_->sample_) {
        leading_ = player.LeadingSample(*blendData_);
        from_ = player.Position();
        return;
    }

    // 표본은 이미 다 갔다. 간 구간에서 출발한 자리를 구한다.
    from_ = player.Position();
    bool found = false;
    for (const AnimationBlendSamplePlayback& playback : player.Samples()) {
        const bool leads = animation_sync_player::HasMarkers(*blendData_, playback);
        if (leads || (playback.isMoving && !found)) {
            from_ = PositionOf(playback.sample, playback.travel.startSeconds);
            found = true;
        }

        if (leads) {
            leading_ = playback.sample;
            break;
        }
    }
}

AnimationSyncRecord& AnimationSyncPlayer::Record() const noexcept {
    return clip_ != nullptr ? clip_->sync_ : blend_->sync_;
}

float AnimationSyncPlayer::Share() const noexcept {
    return clip_ != nullptr ? clip_->weight_ : 1.0f;
}

bool AnimationSyncPlayer::IsSample() const noexcept {
    return clip_ != nullptr ? clip_->sample_ : blend_->sample_;
}

bool AnimationSyncPlayer::IsMoved() const noexcept {
    return clip_ != nullptr && !clip_->sample_ && clip_->IsMoved();
}

bool AnimationSyncPlayer::Loops() const noexcept {
    return clip_ != nullptr ? clip_->loop_ : blend_->loop_;
}

bool AnimationSyncPlayer::CanMove() const noexcept {
    if (clip_ != nullptr) {
        return clipData_->playLength > 0.0f;
    }

    if (!blend_->sample_) {
        return blend_->Player().CanMove(*blendData_);
    }

    for (const AnimationBlendSamplePlayback& playback : blend_->Player().Samples()) {
        if (playback.isMoving) {
            return true;
        }
    }

    return false;
}

const SharedPtr<const AnimationClipData>* AnimationSyncPlayer::SharedMarkerClip() const noexcept {
    if (clip_ != nullptr) {
        return clipData_->syncMarkers.IsEmpty() ? nullptr : &data_->clips[clip_->Clip()].data;
    }

    return leading_ == NoAnimationBlendSample
               ? nullptr
               : &blendData_->clips[blendData_->samples[leading_].clip].data;
}

AnimationSyncClip AnimationSyncPlayer::MarkerClipIndex() const noexcept {
    ROCKS_ASSERT(MarkerClip() != nullptr);
    AnimationSyncClip index;
    index.path = unit_->Path();
    if (clip_ != nullptr) {
        index.clip = clip_->Clip();
        return index;
    }

    index.blend = blend_->Blend();
    index.clip = blendData_->samples[leading_].clip;
    return index;
}

double AnimationSyncPlayer::Seconds() const noexcept {
    if (clip_ != nullptr) {
        return clip_->start_;
    }

    return blend_->sample_ ? SamplePlayback(leading_).travel.startSeconds
                           : blend_->Player().LeadingSeconds(*blendData_);
}

double AnimationSyncPlayer::Ratio() const noexcept {
    return clip_ != nullptr ? clip_->start_ / static_cast<double>(clipData_->playLength) : from_;
}

double AnimationSyncPlayer::SecondsAt(double ratio) const noexcept {
    if (clip_ != nullptr) {
        return ratio * static_cast<double>(clipData_->playLength);
    }

    const bool isReversed = animation_sync_player::IsReversed(*blendData_, leading_);
    return (isReversed ? 1.0 - ratio : ratio) *
           animation_sync_player::LengthOf(*blendData_, leading_);
}

void AnimationSyncPlayer::EndAlone() noexcept {
    ROCKS_ASSERT(!ended_);
    if (clip_ != nullptr) {
        EndClip(clip_->OwnTravel(*clipData_, clip_->start_, deltaSeconds_), false);
        return;
    }

    if (!blend_->sample_) {
        blend_->player_.EndAdvance(*blendData_);
    }

    ended_ = true;
}

void AnimationSyncPlayer::EndFrom(double seconds) noexcept {
    ROCKS_ASSERT(!ended_);
    if (clip_ != nullptr) {
        EndClip(clip_->OwnTravel(*clipData_, seconds, deltaSeconds_), false);
        return;
    }

    if (!blend_->sample_) {
        const double rate = blend_->Player().LeadingRate(*blendData_);
        blend_->player_.EndAdvanceWith(
            *blendData_,
            MoveClipTime(seconds, deltaSeconds_ * rate,
                         animation_sync_player::LengthOf(*blendData_, leading_), blend_->loop_));
    }

    ended_ = true;
}

void AnimationSyncPlayer::EndFromRatio(double ratio) noexcept {
    ROCKS_ASSERT(!ended_);
    const bool isSame = math::Abs(ratio - Ratio()) <= animation_sync_player::SameRatio;
    if (clip_ != nullptr) {
        EndClip(
            clip_->OwnTravel(*clipData_, isSame ? clip_->start_ : SecondsAt(ratio), deltaSeconds_),
            false);
        return;
    }

    if (!blend_->sample_ && isSame) {
        // 재생 위치로 옮기면 새로 이끄는 표본이 자기 시간을 잃는다.
        blend_->player_.EndAdvance(*blendData_);
    } else if (!blend_->sample_) {
        const ClipTravel travel =
            MoveClipTime(ratio, deltaSeconds_ * blend_->ownSpeed_, 1.0, blend_->loop_);
        from_ = travel.startSeconds;
        blend_->player_.EndAdvanceWith(
            *blendData_,
            AnimationBlendPositionMove{travel.startSeconds, travel.endSeconds, travel.loops});
    }

    ended_ = true;
}

void AnimationSyncPlayer::EndWith(const ClipTravel& travel) noexcept {
    ROCKS_ASSERT(!ended_ && !IsSample());
    if (clip_ != nullptr) {
        EndClip(travel, true);
        return;
    }

    blend_->player_.EndAdvanceWith(*blendData_, travel);
    ended_ = true;
}

void AnimationSyncPlayer::EndWithRatio(const AnimationBlendPositionMove& move) noexcept {
    ROCKS_ASSERT(!ended_ && !IsSample());
    const bool isSame = math::Abs(move.from - Ratio()) <= animation_sync_player::SameRatio;
    const bool isStill = move.loops == 0 && move.from == move.to;
    if (clip_ != nullptr) {
        const double start = isSame ? clip_->start_ : SecondsAt(move.from);
        EndClip({start, isStill ? start : SecondsAt(move.to), move.loops}, true);
        return;
    }

    const double from = isSame ? from_ : move.from;
    blend_->player_.EndAdvanceWith(
        *blendData_, AnimationBlendPositionMove{from, isStill ? from : move.to, move.loops});
    ended_ = true;
}

ClipTravel AnimationSyncPlayer::Travel() const noexcept {
    ROCKS_ASSERT(ended_);
    return clip_ != nullptr ? clip_->travel_ : SamplePlayback(leading_).travel;
}

AnimationBlendPositionMove AnimationSyncPlayer::Move() const noexcept {
    ROCKS_ASSERT(ended_);
    if (clip_ != nullptr) {
        const ClipTravel& travel = clip_->travel_;
        const double length = clipData_->playLength;
        return {travel.startSeconds / length, travel.endSeconds / length, travel.loops};
    }

    const AnimationBlendPlayer& player = blend_->Player();
    // 대표 표본이 옮겨졌을 수 있어 간 구간에서 다시 구한다.
    const double from = leading_ == NoAnimationBlendSample || blend_->sample_
                            ? from_
                            : PositionOf(leading_, SamplePlayback(leading_).travel.startSeconds);
    return {from, player.Position(), player.PositionLoops()};
}

const AnimationBlendSamplePlayback&
AnimationSyncPlayer::SamplePlayback(uint32 sample) const noexcept {
    const Span<const AnimationBlendSamplePlayback> samples = blend_->Player().Samples();
    usize at = 0;
    while (at + 1 < samples.Size() && samples[at].sample != sample) {
        ++at;
    }

    ROCKS_ASSERT(samples[at].sample == sample);
    return samples[at];
}

double AnimationSyncPlayer::PositionOf(uint32 sample, double seconds) const noexcept {
    const double ratio = seconds / animation_sync_player::LengthOf(*blendData_, sample);
    return animation_sync_player::IsReversed(*blendData_, sample) ? 1.0 - ratio : ratio;
}

void AnimationSyncPlayer::EndClip(const ClipTravel& travel, bool follows) noexcept {
    clip_->EndAdvance(*clipData_, travel, deltaSeconds_, follows);
    ended_ = true;
}

} // namespace rocks
