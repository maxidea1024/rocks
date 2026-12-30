#pragma once

#include <Base/Types.h>
#include <Core/Containers/InlineArray.h>

namespace rocks {

// 이 값 이하인 표본 가중은 0으로 본다(UE ZERO_ANIMWEIGHT_THRESH).
inline constexpr float ZeroAnimationBlendWeight = 1.0e-5f;

// 한 입력에서 나오는 표본 수의 상한이다. 격자는 네 점의 표본 셋씩을 섞는다.
inline constexpr usize AnimationBlendMaxWeights = 12;

// 표본 하나가 차지하는 비율이다(Docs/Design/AnimationBlend 4장).
struct AnimationBlendWeight {
    // AnimationBlendData::samples의 번호다.
    uint32 sample = 0;
    float weight = 0.0f;
};

// 한 입력의 표본 가중이다. 같은 표본은 한 번만 있고 합은 1이다.
using AnimationBlendWeights = InlineArray<AnimationBlendWeight, AnimationBlendMaxWeights>;

} // namespace rocks
