#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class AnimationEvaluateContext;

} // namespace rocks

namespace rocks::animation_nodes {

// 의미가 없는 입력도 시간을 진행하게 할 때 주는 가중이다. 의미 있는 가중의 두 배라 그 아래의 노드가
// 멈추지 않는다(UE가 늘 갱신하는 입력에 주는 값).
inline constexpr float AlwaysUpdateWeight = 0.00002f;

// 입력 여럿을 가중으로 섞어 노드의 결과로 삼는다. 여럿 섞기와 고르기가 함께 쓴다. 노드의 상태에
// 두면 자리를 다시 쓴다.
class PoseMixer {
public:
    explicit PoseMixer(Allocator& allocator) noexcept
        : poses_(allocator), channels_(allocator), curves_(allocator), weights_(allocator),
          boneWeights_(allocator) {
    }

    // 입력 count개를 섞을 자리를 잡는다. 오류: 할당 실패.
    Result<void> Reserve(uint32 count) noexcept;

    // 이번에 평가한 입력을 weights(입력마다 하나)로 섞는다. 하나뿐이고 가중이 1이면 그대로
    // 넘긴다. 하나도 없으면 참조 pose이고, 가산이면 움직임 없음이다. 오류: 할당 실패.
    //
    // boneWeights를 주면 자세와 속성은 본마다 그 가중으로 섞고, 커브만 weights로 섞는다. 입력마다
    // 본 수만큼 이어져 있고, 평가한 입력의 계산할 본의 칸만 읽는다. 본마다 합이 1이다.
    Result<void> Mix(AnimationEvaluateContext& context, Span<const float> weights,
                     Span<const float> boneWeights = {}) noexcept;

private:
    Result<void> BlendAttributes(AnimationEvaluateContext& context,
                                 AnimationAttributeSet& out) const noexcept;

    // Mix 하나 안에서만 쓰는 목록이다.
    Array<Span<const Transform3f>> poses_;
    Array<const PoseChannels*> channels_;
    Array<const CurveSet*> curves_;
    Array<float> weights_;
    Array<Span<const float>> boneWeights_;
};

} // namespace rocks::animation_nodes
