#include "AnimationBlendDamping.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendWeightSmoother.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_weight_smoother {

constexpr double ZeroWeight = static_cast<double>(ZeroAnimationBlendWeight);

// 가중 하나를 목표로 보낸다(UE SmoothWeight). 속도가 0이면 바로 바뀐다.
animation_blend_detail::DampedValue SmoothWeight(animation_blend_detail::DampedValue from,
                                                 double target, double deltaSeconds, double speed,
                                                 bool easeInOut) noexcept {
    if (speed <= 0.0) {
        return {target, 0.0};
    }

    if (!easeInOut) {
        const double step = speed * deltaSeconds;
        return {math::Clamp(target, from.value - step, from.value + step), 0.0};
    }

    animation_blend_detail::DampedValue to = animation_blend_detail::SmoothCritically(
        from, target, deltaSeconds, animation_blend_detail::InvertSmoothing(speed));
    // 정규화하며 가중과 속도의 비가 바뀌어 0과 1을 조금 지나칠 수 있다.
    if (to.value < 0.0) {
        to = {0.0, math::Max(to.rate, 0.0)};
    } else if (to.value > 1.0) {
        to = {1.0, math::Min(to.rate, 0.0)};
    }

    return to;
}

} // namespace animation_blend_weight_smoother

Result<void> AnimationBlendWeightSmoother::Initialize(const AnimationBlendData& data) noexcept {
    ROCKS_ASSERT(!data.samples.IsEmpty());
    const usize sampleCount = data.samples.Size();
    const usize boneCount = data.boneSpeeds.Size();
    AnimationBlendWeightSmoother created(states_.GetAllocator());
    if (auto sized = created.states_.TryResize(sampleCount); !sized) {
        return sized;
    }

    if (auto sized = created.boneStates_.TryResize(sampleCount * boneCount); !sized) {
        return sized;
    }

    if (auto sized = created.boneWeights_.TryResize(sampleCount * boneCount); !sized) {
        return sized;
    }

    if (auto reserved = created.weights_.TryReserve(sampleCount); !reserved) {
        return reserved;
    }

    created.boneCount_ = boneCount;
    *this = Move(created);
    return Result<void>::Success();
}

void AnimationBlendWeightSmoother::Reset() noexcept {
    for (SampleState& state : states_) {
        state = SampleState{};
    }

    for (Channel& channel : boneStates_) {
        channel = Channel{};
    }

    weights_.Clear();
    started_ = false;
}

void AnimationBlendWeightSmoother::Advance(const AnimationBlendData& data,
                                           Span<const AnimationBlendWeight> targets,
                                           double deltaSeconds) noexcept {
    ROCKS_ASSERT(data.samples.Size() == states_.Size() && data.boneSpeeds.Size() == boneCount_);
    ROCKS_ASSERT(math::IsFinite(deltaSeconds) && deltaSeconds >= 0.0);
    SetTargets(targets);
    if (started_) {
        SmoothSamples(data, deltaSeconds);
        NormalizeStates();
    } else {
        SnapToTargets();
        started_ = deltaSeconds > animation_blend_detail::SmoothingMinDeltaSeconds;
    }

    DropFaded();
    WriteWeights();
}

Span<const float> AnimationBlendWeightSmoother::BoneWeights(uint32 sample) const noexcept {
    ROCKS_ASSERT(sample < states_.Size());
    return boneWeights_.View().Slice(sample * boneCount_, boneCount_);
}

void AnimationBlendWeightSmoother::SetTargets(Span<const AnimationBlendWeight> targets) noexcept {
    for (SampleState& state : states_) {
        state.target = 0.0;
    }

    for (const AnimationBlendWeight& target : targets) {
        ROCKS_ASSERT(target.sample < states_.Size());
        states_[target.sample].target = static_cast<double>(target.weight);
        states_[target.sample].tracked = true;
    }
}

void AnimationBlendWeightSmoother::SnapToTargets() noexcept {
    for (usize sample = 0; sample < states_.Size(); ++sample) {
        SampleState& state = states_[sample];
        state.total = {state.target, 0.0};
        for (usize bone = 0; bone < boneCount_; ++bone) {
            BoneChannels(sample)[bone] = state.total;
        }
    }
}

void AnimationBlendWeightSmoother::SmoothSamples(const AnimationBlendData& data,
                                                 double deltaSeconds) noexcept {
    const auto smooth = [&](Channel& channel, double target, float speed) noexcept {
        const animation_blend_detail::DampedValue to =
            animation_blend_weight_smoother::SmoothWeight({channel.weight, channel.rate}, target,
                                                          deltaSeconds, static_cast<double>(speed),
                                                          data.weightEaseInOut);
        channel = {to.value, to.rate};
    };
    for (usize sample = 0; sample < states_.Size(); ++sample) {
        SampleState& state = states_[sample];
        if (!state.tracked) {
            continue;
        }

        smooth(state.total, state.target, data.weightSpeed);
        for (usize bone = 0; bone < boneCount_; ++bone) {
            smooth(BoneChannels(sample)[bone], state.target, data.boneSpeeds[bone].speed);
        }
    }
}

// 전체 가중과 본 항목마다 합이 1이 되게 나눈다. 나눌 합이 없으면 목표 가중을 쓴다. targets의 합이
// 1이면 합이 0이 되지 않으므로 방어용이다. tracked가 아닌 표본은 가중과 목표가 모두 0이다.
void AnimationBlendWeightSmoother::NormalizeStates() noexcept {
    const auto normalize = [this](auto&& channelOf) noexcept {
        double sum = 0.0;
        for (usize sample = 0; sample < states_.Size(); ++sample) {
            sum += states_[sample].tracked ? channelOf(sample).weight : 0.0;
        }

        for (usize sample = 0; sample < states_.Size(); ++sample) {
            if (!states_[sample].tracked) {
                continue;
            }

            Channel& channel = channelOf(sample);
            if (sum > animation_blend_weight_smoother::ZeroWeight) {
                channel.weight /= sum;
            } else {
                channel = {states_[sample].target, 0.0};
            }
        }
    };
    normalize([this](usize sample) noexcept -> Channel& { return states_[sample].total; });
    for (usize bone = 0; bone < boneCount_; ++bone) {
        normalize(
            [this, bone](usize sample) noexcept -> Channel& { return BoneChannels(sample)[bone]; });
    }
}

// 다 사라진 표본의 상태를 비운다. 목표가 있는 표본은 남긴다. 비우면 가중이 천천히 오르는 표본이
// 프레임마다 0에서 다시 시작해 영영 나타나지 않는다.
void AnimationBlendWeightSmoother::DropFaded() noexcept {
    for (usize sample = 0; sample < states_.Size(); ++sample) {
        SampleState& state = states_[sample];
        if (!state.tracked) {
            continue;
        }

        state.tracked = state.target > 0.0 || IsVisible(sample);
        if (state.tracked) {
            continue;
        }

        state = SampleState{};
        for (usize bone = 0; bone < boneCount_; ++bone) {
            BoneChannels(sample)[bone] = Channel{};
        }
    }
}

// 보이는 표본만 모아 합이 1이 되게 나눈다. 상태는 그대로 둔다.
void AnimationBlendWeightSmoother::WriteWeights() noexcept {
    weights_.Clear();
    double sum = 0.0;
    for (usize sample = 0; sample < states_.Size(); ++sample) {
        if (states_[sample].tracked && IsVisible(sample)) {
            sum += states_[sample].total.weight;
            // 표본 수만큼 자리를 잡아 실패하지 않는다.
            (void)weights_.TryPushBack(AnimationBlendWeight{static_cast<uint32>(sample), 0.0f});
        }
    }

    for (AnimationBlendWeight& weight : weights_) {
        weight.weight = static_cast<float>(states_[weight.sample].total.weight / sum);
    }

    for (usize bone = 0; bone < boneCount_; ++bone) {
        double boneSum = 0.0;
        for (const AnimationBlendWeight& weight : weights_) {
            boneSum += BoneChannels(weight.sample)[bone].weight;
        }

        for (const AnimationBlendWeight& weight : weights_) {
            boneWeights_[weight.sample * boneCount_ + bone] =
                static_cast<float>(BoneChannels(weight.sample)[bone].weight / boneSum);
        }
    }

    weights_.Sort([](const AnimationBlendWeight& left, const AnimationBlendWeight& right) noexcept {
        return left.weight != right.weight ? left.weight > right.weight
                                           : left.sample < right.sample;
    });
}

bool AnimationBlendWeightSmoother::IsVisible(usize sample) const noexcept {
    using animation_blend_weight_smoother::ZeroWeight;
    if (states_[sample].total.weight > ZeroWeight) {
        return true;
    }

    for (usize bone = 0; bone < boneCount_; ++bone) {
        if (boneStates_[sample * boneCount_ + bone].weight > ZeroWeight) {
            return true;
        }
    }

    return false;
}

AnimationBlendWeightSmoother::Channel*
AnimationBlendWeightSmoother::BoneChannels(usize sample) noexcept {
    return boneStates_.Data() + sample * boneCount_;
}

} // namespace rocks
