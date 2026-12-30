#pragma once

#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct AnimationBlendData;

// 애니메이션 블렌드 재생 하나의 가중 완화다(UE UBlendSpace::InterpolateWeightOfSampleData —
// Docs/Design/AnimationBlend 5.2절). 표본 가중을 목표로 서서히 보내고, 본별 속도가 있으면 항목마다
// 가중을 따로 갖는다. 사라진 표본은 가중이 0이 될 때까지 남는다.
//
// 사용 예:
//   AnimationBlendWeightSmoother smoother(allocator);
//   if (auto ready = smoother.Initialize(data); !ready) { return ready; }
//   FindAnimationBlendWeights(data.axes.View(), data.layout, smoothedInput, triangle, targets);
//   smoother.Advance(data, targets.View(), deltaSeconds);
//   for (const AnimationBlendWeight& weight : smoother.Weights()) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 바꾼다. 바꾸지 않는
// 동안에는 여러 스레드가 읽어도 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationBlendWeightSmoother {
public:
    explicit AnimationBlendWeightSmoother(Allocator& allocator) noexcept
        : states_(allocator), boneStates_(allocator), boneWeights_(allocator), weights_(allocator) {
    }

    // data로 새로 시작한다. 모든 표본과 본 항목의 자리를 여기에서 잡으므로 Advance는 할당하지
    // 않는다. 오류: 할당 실패. 실패하면 이 객체는 그대로다.
    Result<void> Initialize(const AnimationBlendData& data) noexcept;

    // 처음 상태로 되돌린다. 다음 진행이 목표 가중에서 다시 시작한다.
    void Reset() noexcept;

    // 시간을 deltaSeconds만큼 진행하며 가중을 targets로 보낸다. 시간이 0.0001초를
    // 넘는 첫 진행까지는 targets를 그대로 쓴다(AnimationBlendInputSmoother와 같은 기준이다).
    //
    // 인자: targets는 FindAnimationBlendWeights의 결과다. 번호가 겹치지 않고 합이 1이다.
    // 계약(ROCKS_ASSERT): data는 Initialize에 준 것과 같다. deltaSeconds는 유한하고 0 이상이다.
    void Advance(const AnimationBlendData& data, Span<const AnimationBlendWeight> targets,
                 double deltaSeconds) noexcept;

    // 재생할 표본과 전체 가중이다. 가중이 큰 순서이고, 같으면 번호 순서다. 합은 1이다. 전체 가중이
    // 0이어도 본별 가중이 남은 표본은 들어 있다. 다음 Advance, Initialize, Reset까지 유효하다.
    Span<const AnimationBlendWeight> Weights() const noexcept {
        return weights_.View();
    }

    // Weights()에 있는 표본의 본별 가중이다. AnimationBlendData::boneSpeeds와 같은 순서이고,
    // 항목마다 Weights()의 표본을 모두 더하면 1이다. 본별 속도가 없으면 비어 있다. 본이 쓸 항목은
    // BuildAnimationBlendBoneEntries로 구하고, NoAnimationBlendBoneEntry인 본은 전체 가중을 쓴다.
    // 유효 기간은 위와 같다.
    Span<const float> BoneWeights(uint32 sample) const noexcept;

private:
    struct Channel {
        double weight = 0.0;
        double rate = 0.0;
    };

    struct SampleState {
        Channel total;
        double target = 0.0;
        // 가중이 남아 있거나 목표가 있다.
        bool tracked = false;
    };

    void SetTargets(Span<const AnimationBlendWeight> targets) noexcept;
    void SnapToTargets() noexcept;
    void SmoothSamples(const AnimationBlendData& data, double deltaSeconds) noexcept;
    void NormalizeStates() noexcept;
    void DropFaded() noexcept;
    void WriteWeights() noexcept;
    bool IsVisible(usize sample) const noexcept;
    Channel* BoneChannels(usize sample) noexcept;

    // 표본 번호 순서다.
    Array<SampleState> states_;
    // 표본마다 본 항목 수만큼이다.
    Array<Channel> boneStates_;
    Array<float> boneWeights_;
    Array<AnimationBlendWeight> weights_;
    usize boneCount_ = 0;
    bool started_ = false;
};

} // namespace rocks
