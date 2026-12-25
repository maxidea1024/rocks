#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/Blend/AnimationBlendRateScale.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_player {

// 표본의 배율이다. 아주 작은 두 배율의 곱이 0이 되지 않게 double로 곱한다.
double RateScaleOf(const AnimationBlendSample& sample, const AnimationClipData& clip) noexcept {
    return static_cast<double>(clip.rateScale) * static_cast<double>(sample.rateScale);
}

bool IsMoving(const AnimationBlendSample& sample, const AnimationClipData& clip) noexcept {
    return !sample.useSingleFrame && clip.playLength > 0.0f;
}

bool IsRelevant(float weight) noexcept {
    return weight > ZeroAnimationBlendWeight;
}

// 재생 위치에 놓인 움직이는 표본의 클립 시간이다. 배율이 음수면 끝에서 처음으로 간다.
double ClipSeconds(const AnimationBlendSample& sample, const AnimationClipData& clip,
                   double position) noexcept {
    const double ratio = RateScaleOf(sample, clip) < 0.0 ? 1.0 - position : position;
    return ratio * static_cast<double>(clip.playLength);
}

// 재생 위치가 1초에 가는 거리다(블렌드 길이의 역수). 움직이는 표본이 없으면 0이다.
double PositionSpeed(const AnimationBlendData& data,
                     Span<const AnimationBlendWeight> weights) noexcept {
    double speed = 0.0;
    double total = 0.0;
    for (const AnimationBlendWeight& weight : weights) {
        const AnimationBlendSample& sample = data.samples[weight.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        if (!IsMoving(sample, clip)) {
            continue;
        }

        const double share = static_cast<double>(weight.weight);
        speed +=
            share * math::Abs(RateScaleOf(sample, clip)) / static_cast<double>(clip.playLength);
        total += share;
    }

    return total > 0.0 ? speed / total : 0.0;
}

} // namespace animation_blend_player

Result<void> AnimationBlendPlayer::Initialize(const AnimationBlendData& data) noexcept {
    AnimationBlendPlayer created(samples_.GetAllocator());
    if (auto ready = created.inputSmoother_.Initialize(data.axes.View()); !ready) {
        return ready;
    }

    if (auto ready = created.weightSmoother_.Initialize(data); !ready) {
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
    samples_.Clear();
    position_ = 0.0;
    smoothedInput_ = Vec2d();
    triangle_ = 0;
}

void AnimationBlendPlayer::Advance(const AnimationBlendData& data,
                                   const AnimationBlendStep& step) noexcept {
    ROCKS_ASSERT(math::IsFinite(step.playRate));
    ROCKS_ASSERT(math::IsFinite(step.deltaSeconds) && step.deltaSeconds >= 0.0);
    smoothedInput_ = inputSmoother_.Advance(data.axes.View(), step.input, step.deltaSeconds);
    AnimationBlendWeights targets;
    FindAnimationBlendWeights(data.axes.View(), data.layout, smoothedInput_, triangle_, targets);
    weightSmoother_.Advance(data, targets.View(), step.deltaSeconds);

    const double rate =
        static_cast<double>(step.playRate) *
        AnimationBlendRateScale(data.axes.View(), data.rateAxis, step.input, smoothedInput_);
    const double speed = animation_blend_player::PositionSpeed(data, weightSmoother_.Weights());
    WriteSamples(data, AdvancePosition(step.deltaSeconds * rate * speed, step.loop));
}

AnimationBlendPlayer::PositionMove AnimationBlendPlayer::AdvancePosition(double distance,
                                                                         bool loop) const noexcept {
    // 배율과 시간이 아주 크면 곱이 유한하지 않을 수 있다.
    constexpr double MaxDistance = 1.0e15;
    const double next = position_ + math::Clamp(distance, -MaxDistance, MaxDistance);
    if (next >= 0.0 && next <= 1.0) {
        return {position_, next, 0};
    }

    if (!loop) {
        return {position_, math::Clamp(next, 0.0, 1.0), 0};
    }

    // 끝에 딱 닿은 위치는 넘어가지 않고 끝에 남는다(위). 그래서 넘어간 위치는 늘 한 바퀴 이상이다.
    const double laps = math::Floor(next);
    constexpr double MaxLoops = static_cast<double>(AnimationBlendMaxLoops);
    return {position_, next - laps, static_cast<int32>(math::Clamp(laps, -MaxLoops, MaxLoops))};
}

void AnimationBlendPlayer::WriteSamples(const AnimationBlendData& data,
                                        const PositionMove& move) noexcept {
    using namespace animation_blend_player;
    position_ = move.to;
    samples_.Clear();
    for (const AnimationBlendWeight& weight : weightSmoother_.Weights()) {
        const AnimationBlendSample& sample = data.samples[weight.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        const bool isFirst = samples_.IsEmpty();
        AnimationBlendSamplePlayback playback;
        playback.sample = weight.sample;
        playback.weight = weight.weight;
        playback.isMoving = IsMoving(sample, clip);
        playback.travel = {static_cast<double>(sample.singleFrameTime),
                           static_cast<double>(sample.singleFrameTime), 0};
        if (playback.isMoving) {
            playback.travel = {ClipSeconds(sample, clip, move.from),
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
    ROCKS_ASSERT(math::IsFinite(position));
    position_ = math::Clamp(position, 0.0, 1.0);
    for (AnimationBlendSamplePlayback& playback : samples_) {
        if (!playback.isMoving) {
            continue;
        }

        const AnimationBlendSample& sample = data.samples[playback.sample];
        const AnimationClipData& clip = *data.clips[sample.clip].data;
        playback.travel = {playback.travel.endSeconds,
                           animation_blend_player::ClipSeconds(sample, clip, position_), 0};
    }
}

} // namespace rocks
