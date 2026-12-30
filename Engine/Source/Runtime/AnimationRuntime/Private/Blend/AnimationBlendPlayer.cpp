#include "AnimationBlendSampleTime.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/Blend/AnimationBlendRateScale.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_player {

using animation_blend_detail::ClipSeconds;
using animation_blend_detail::IsMovingSample;
using animation_blend_detail::RateScaleOf;

bool IsRelevant(float weight) noexcept {
    return weight > ZeroAnimationBlendWeight;
}

// 재생 위치가 1초에 가는 거리다(블렌드 길이의 역수). 움직이는 표본이 없으면 비어 있다.
Optional<double> PositionSpeed(const AnimationBlendData& data,
                               Span<const AnimationBlendWeight> weights) noexcept {
    double speed = 0.0;
    double total = 0.0;
    for (const AnimationBlendWeight& weight : weights) {
        const AnimationBlendSample& sample = data.samples[weight.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        if (!IsMovingSample(sample, clip)) {
            continue;
        }

        const double share = static_cast<double>(weight.weight);
        speed +=
            share * math::Abs(RateScaleOf(sample, clip)) / static_cast<double>(clip.playLength);
        total += share;
    }

    return total > 0.0 ? Optional<double>(speed / total) : Optional<double>();
}

// 이끄는 표본이 자기 시간으로 갈 때 재생 위치가 1초에 가는 거리다.
double LeaderSpeed(const AnimationBlendData& data, uint32 leader) noexcept {
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = *data.clips[sample.clip].data;
    return math::Abs(RateScaleOf(sample, clip)) / static_cast<double>(clip.playLength);
}

// 재생 배율 1로 스스로 갈 때 재생 위치가 1초에 가는 거리다. 움직이는 표본이 없으면 0이다.
double UnscaledSpeed(const AnimationBlendData& data,
                     Span<const AnimationBlendWeight> weights) noexcept {
    const uint32 leader = AnimationBlendMarkerSync::FindLeader(data, weights);
    return leader != NoAnimationBlendSample && !data.matchMarkerPhases
               ? LeaderSpeed(data, leader)
               : PositionSpeed(data, weights).ValueOr(0.0);
}

// 이 거리보다 가까운 두 재생 위치는 같다. 클립 시간에서 되돌리며 생긴 반올림이다.
constexpr double SamePosition = 1.0e-9;

} // namespace animation_blend_player

Result<void> AnimationBlendPlayer::Initialize(const AnimationBlendData& data) noexcept {
    AnimationBlendPlayer created(samples_.GetAllocator());
    if (auto ready = created.inputSmoother_.Initialize(data.axes.View()); !ready) {
        return ready;
    }

    if (auto ready = created.weightSmoother_.Initialize(data); !ready) {
        return ready;
    }

    if (auto ready = created.markerSync_.Initialize(data); !ready) {
        return ready;
    }

    if (auto reserved = created.samples_.TryReserve(data.samples.Size()); !reserved) {
        return reserved;
    }

    *this = Move(created);
    return Result<void>::Success();
}

void AnimationBlendPlayer::Reset() noexcept {
    inputSmoother_.Reset();
    weightSmoother_.Reset();
    markerSync_.Reset();
    samples_.Clear();
    position_ = 0.0;
    positionSpeed_ = 0.0;
    hasMovingSample_ = false;
    positionLoops_ = 0;
    smoothedInput_ = Vec2d();
    triangle_ = 0;
    loop_ = true;
    isAdvancing_ = false;
}

// 입력을 완화하고 표본의 가중을 구한다.
void AnimationBlendPlayer::AdvanceWeights(const AnimationBlendData& data,
                                          const AnimationBlendStep& step) noexcept {
    ROCKS_ASSERT(!isAdvancing_);
    ROCKS_ASSERT(math::IsFinite(step.deltaSeconds) && step.deltaSeconds >= 0.0);
    smoothedInput_ = inputSmoother_.Advance(data.axes.View(), step.input, step.deltaSeconds);
    AnimationBlendWeights targets;
    FindAnimationBlendWeights(data.axes.View(), data.layout, smoothedInput_, triangle_, targets);
    weightSmoother_.Advance(data, targets.View(), step.deltaSeconds);
    loop_ = step.loop;
}

void AnimationBlendPlayer::Advance(const AnimationBlendData& data,
                                   const AnimationBlendStep& step) noexcept {
    BeginAdvance(data, step);
    EndAdvance(data);
}

void AnimationBlendPlayer::BeginAdvance(const AnimationBlendData& data,
                                        const AnimationBlendStep& step) noexcept {
    ROCKS_ASSERT(math::IsFinite(step.playRate));
    AdvanceWeights(data, step);
    deltaSeconds_ = step.deltaSeconds;
    rate_ = static_cast<double>(step.playRate) *
            AnimationBlendRateScale(data.axes.View(), data.rateAxis, step.input, smoothedInput_);
    isAdvancing_ = true;
}

uint32 AnimationBlendPlayer::LeadingSample(const AnimationBlendData& data) const noexcept {
    ROCKS_ASSERT(isAdvancing_);
    return AnimationBlendMarkerSync::FindLeader(data, weightSmoother_.Weights());
}

double AnimationBlendPlayer::LeadingSeconds(const AnimationBlendData& data) const noexcept {
    const uint32 leader = LeadingSample(data);
    ROCKS_ASSERT(leader != NoAnimationBlendSample);
    if (!data.matchMarkerPhases) {
        return markerSync_.StartSeconds(data, leader, position_, loop_);
    }

    const AnimationBlendSample& sample = data.samples[leader];
    return animation_blend_detail::ClipSeconds(sample, *data.clips[sample.clip].data, position_);
}

double AnimationBlendPlayer::LeadingRate(const AnimationBlendData& data) const noexcept {
    const uint32 leader = LeadingSample(data);
    ROCKS_ASSERT(leader != NoAnimationBlendSample);
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = *data.clips[sample.clip].data;
    const double scale = animation_blend_detail::RateScaleOf(sample, clip);
    if (!data.matchMarkerPhases) {
        return rate_ * scale;
    }

    const double speed = OwnPositionSpeed(data) * static_cast<double>(clip.playLength);
    return scale < 0.0 ? -speed : speed;
}

bool AnimationBlendPlayer::CanMove(const AnimationBlendData& data) const noexcept {
    ROCKS_ASSERT(isAdvancing_);
    return animation_blend_player::PositionSpeed(data, weightSmoother_.Weights()).HasValue();
}

double AnimationBlendPlayer::OwnPositionSpeed(const AnimationBlendData& data) const noexcept {
    ROCKS_ASSERT(isAdvancing_);
    return rate_ * animation_blend_player::UnscaledSpeed(data, weightSmoother_.Weights());
}

double AnimationBlendPlayer::Length(const AnimationBlendData& data) const noexcept {
    const double speed = animation_blend_player::UnscaledSpeed(data, weightSmoother_.Weights());
    return speed > 0.0 ? 1.0 / speed : 0.0;
}

void AnimationBlendPlayer::EndAdvance(const AnimationBlendData& data) noexcept {
    ROCKS_ASSERT(isAdvancing_);
    const AnimationBlendPositionMove move = MovePosition(data);
    isAdvancing_ = false;
    WriteSamples(data, move);
}

void AnimationBlendPlayer::EndAdvanceWith(const AnimationBlendData& data,
                                          const ClipTravel& travel) noexcept {
    const uint32 leader = LeadingSample(data);
    ROCKS_ASSERT(leader != NoAnimationBlendSample);
    const Span<const AnimationBlendWeight> weights = weightSmoother_.Weights();
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = *data.clips[sample.clip].data;
    const double length = static_cast<double>(clip.playLength);
    ROCKS_ASSERT(travel.startSeconds >= 0.0 && travel.startSeconds <= length);
    ROCKS_ASSERT(travel.endSeconds >= 0.0 && travel.endSeconds <= length);
    if (!data.matchMarkerPhases) {
        FinishWith(data, markerSync_.FollowWith(data, weights, leader, position_, travel, loop_));
        return;
    }

    const bool isReversed = animation_blend_detail::RateScaleOf(sample, clip) < 0.0;
    const auto positionOf = [&](double seconds) noexcept {
        return isReversed ? 1.0 - seconds / length : seconds / length;
    };
    AnimationBlendPositionMove move;
    move.from = positionOf(travel.startSeconds);
    if (math::Abs(move.from - position_) <= animation_blend_player::SamePosition) {
        move.from = position_;
    }

    move.to = travel.Moved() ? positionOf(travel.endSeconds) : move.from;
    move.loops = isReversed ? -travel.loops : travel.loops;
    markerSync_.MatchPhases(data, weights, leader, move, loop_);
    FinishWith(data, move);
}

void AnimationBlendPlayer::EndAdvanceWith(const AnimationBlendData& data,
                                          const AnimationBlendPositionMove& move) noexcept {
    ROCKS_ASSERT(move.from >= 0.0 && move.from <= 1.0 && move.to >= 0.0 && move.to <= 1.0);
    const uint32 leader = LeadingSample(data);
    const Span<const AnimationBlendWeight> weights = weightSmoother_.Weights();
    if (leader == NoAnimationBlendSample) {
        markerSync_.Reset();
        FinishWith(data, move);
        return;
    }

    if (data.matchMarkerPhases) {
        markerSync_.MatchPhases(data, weights, leader, move, loop_);
        FinishWith(data, move);
        return;
    }

    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = *data.clips[sample.clip].data;
    const bool isReversed = animation_blend_detail::RateScaleOf(sample, clip) < 0.0;
    const ClipTravel travel{animation_blend_detail::ClipSeconds(sample, clip, move.from),
                            animation_blend_detail::ClipSeconds(sample, clip, move.to),
                            isReversed ? -move.loops : move.loops};
    AnimationBlendPositionMove moved =
        markerSync_.FollowWith(data, weights, leader, position_, travel, loop_);
    if (travel.Moved()) {
        // 클립 시간에서 되돌린 값은 반올림이 다를 수 있다.
        moved.to = move.to;
    }

    FinishWith(data, moved);
}

// 밖에서 정한 구간을 간 진행을 끝낸다.
void AnimationBlendPlayer::FinishWith(const AnimationBlendData& data,
                                      const AnimationBlendPositionMove& move) noexcept {
    const double distance = move.to - move.from + static_cast<double>(move.loops);
    const bool isStopped = distance == 0.0 && !loop_ && (move.to <= 0.0 || move.to >= 1.0);
    if (deltaSeconds_ > 0.0 && !isStopped) {
        positionSpeed_ = distance / deltaSeconds_;
    } else if (!hasMovingSample_) {
        positionSpeed_ = OwnPositionSpeed(data);
    }

    hasMovingSample_ = CanMove(data);
    isAdvancing_ = false;
    WriteSamples(data, move);
}

void AnimationBlendPlayer::AdvanceTo(const AnimationBlendData& data, const AnimationBlendStep& step,
                                     double position, bool passes) noexcept {
    ROCKS_ASSERT(math::IsFinite(position));
    AdvanceWeights(data, step);
    positionSpeed_ = 0.0;
    hasMovingSample_ = false;
    const double target = math::Clamp(position, 0.0, 1.0);
    AnimationBlendPositionMove move{target, target, 0};
    if (passes) {
        const ClipTravel travel = TravelClipTo(position_, target, 1.0, loop_);
        move = {travel.startSeconds, travel.endSeconds, travel.loops};
    }

    const Span<const AnimationBlendWeight> weights = weightSmoother_.Weights();
    const uint32 leader = AnimationBlendMarkerSync::FindLeader(data, weights);
    if (leader == NoAnimationBlendSample || !passes) {
        markerSync_.Reset();
    }

    if (leader != NoAnimationBlendSample) {
        if (data.matchMarkerPhases) {
            markerSync_.MatchPhases(data, weights, leader, move, loop_);
        } else {
            move = markerSync_.FollowTo(data, weights, leader, move, loop_);
        }
    }

    WriteSamples(data, move);
}

// 재생 위치를 진행하고, 마커를 쓰면 마커가 있는 표본의 구간도 정한다(6.2절).
AnimationBlendPositionMove
AnimationBlendPlayer::MovePosition(const AnimationBlendData& data) noexcept {
    const Span<const AnimationBlendWeight> weights = weightSmoother_.Weights();
    const uint32 leader = AnimationBlendMarkerSync::FindLeader(data, weights);
    if (leader != NoAnimationBlendSample && !data.matchMarkerPhases) {
        positionSpeed_ = rate_ * animation_blend_player::LeaderSpeed(data, leader);
        hasMovingSample_ = true;
        return markerSync_.Follow(data, weights, leader, position_, deltaSeconds_, rate_, loop_);
    }

    // 배율과 속도를 먼저 곱한다. 둘의 곱은 유한하므로 시간이 아주 커도 NaN이 되지 않는다.
    const Optional<double> speed = animation_blend_player::PositionSpeed(data, weights);
    hasMovingSample_ = speed.HasValue();
    positionSpeed_ = rate_ * speed.ValueOr(0.0);
    const double distance =
        animation_blend_detail::ClampDistance(deltaSeconds_ * positionSpeed_, 1.0);
    const animation_blend_detail::WrappedValue to =
        animation_blend_detail::WrapToLength(position_ + distance, 1.0, loop_);
    const AnimationBlendPositionMove move{position_, to.value, CountClipTravelLoops(to.laps)};
    if (leader != NoAnimationBlendSample) {
        markerSync_.MatchPhases(data, weights, leader, move, loop_);
    } else {
        markerSync_.Reset();
    }

    return move;
}

void AnimationBlendPlayer::WriteSamples(const AnimationBlendData& data,
                                        const AnimationBlendPositionMove& move) noexcept {
    using namespace animation_blend_player;
    position_ = move.to;
    positionLoops_ = move.loops;
    samples_.Clear();
    for (const AnimationBlendWeight& weight : weightSmoother_.Weights()) {
        const AnimationBlendSample& sample = data.samples[weight.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        const bool isFirst = samples_.IsEmpty();
        AnimationBlendSamplePlayback playback;
        playback.sample = weight.sample;
        playback.weight = weight.weight;
        playback.isMoving = IsMovingSample(sample, clip);
        playback.travel = {static_cast<double>(sample.singleFrameTime),
                           static_cast<double>(sample.singleFrameTime), 0};
        if (playback.isMoving) {
            const ClipTravel* synced = markerSync_.Travel(weight.sample);
            playback.travel =
                synced != nullptr
                    ? *synced
                    : ClipTravel{ClipSeconds(sample, clip, move.from),
                                 ClipSeconds(sample, clip, move.to),
                                 RateScaleOf(sample, clip) < 0.0 ? -move.loops : move.loops};
            // 가중이 가장 큰 표본이 멈춘 표본이면 아무 이벤트도 내지 않는다(6.3절).
            playback.sendsEvents =
                IsRelevant(weight.weight) &&
                (data.eventMode == AnimationBlendEventMode::AllSamples ||
                 (data.eventMode == AnimationBlendEventMode::HighestWeight && isFirst));
        }

        // Initialize가 자리를 잡아 실패하지 않는다.
        (void)samples_.TryPushBack(playback);
    }
}

void AnimationBlendPlayer::SetPosition(const AnimationBlendData& data, double position) noexcept {
    ROCKS_ASSERT(math::IsFinite(position) && !isAdvancing_);
    position_ = math::Clamp(position, 0.0, 1.0);
    markerSync_.Reset();
    const Span<const AnimationBlendWeight> weights = weightSmoother_.Weights();
    const uint32 leader = AnimationBlendMarkerSync::FindLeader(data, weights);
    if (leader != NoAnimationBlendSample) {
        if (data.matchMarkerPhases) {
            markerSync_.MatchPhases(data, weights, leader, {position_, position_, 0}, loop_);
        } else {
            (void)markerSync_.Follow(data, weights, leader, position_, 0.0, 0.0, loop_);
        }
    }

    for (AnimationBlendSamplePlayback& playback : samples_) {
        if (!playback.isMoving) {
            continue;
        }

        const AnimationBlendSample& sample = data.samples[playback.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        const ClipTravel* synced = markerSync_.Travel(playback.sample);
        playback.travel = {playback.travel.endSeconds,
                           synced != nullptr
                               ? synced->endSeconds
                               : animation_blend_detail::ClipSeconds(sample, clip, position_),
                           0};
    }
}

} // namespace rocks
