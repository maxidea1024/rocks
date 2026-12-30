#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Text/Name.h>

namespace rocks {

struct TangentCurve;

// 본별 블렌드가 거쳐 가는 블렌드 하나다(Docs/Design/AnimationComposition 7.3절). 블렌드를 도중에
// 바꾸면 본마다 와 있는 곳이 달라서, 앞 블렌드가 어디까지 갔는지 함께 기억한다.
struct AnimationCompositionBlendStep {
    // 이 블렌드의 본별 블렌드 프로필이다. 비어 있거나 메시에 없으면 모든 본이 같은 시간에 간다.
    Name boneProfile;
    // 재생 가중의 처음과 끝이다.
    float from = 0.0f;
    float to = 1.0f;
    // 지난 시간의 비율(0–1)이다. 곡선을 적용하기 전의 값이다.
    float alpha = 1.0f;
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 커브다(키가 하나 이상). 재생이 소유한다.
    const TangentCurve* customCurve = nullptr;
};

// 오래된 것부터 놓은 블렌드 단계들이다. 마지막이 지금 블렌드다. 끝나지 않은 블렌드를 이어서 바꿀
// 때만 늘어나고, 넘치면 재생기가 가장 오래된 것부터 버린다.
inline constexpr usize MaxAnimationCompositionBlendSteps = 5;
using AnimationCompositionBlendSteps =
    InlineArray<AnimationCompositionBlendStep, MaxAnimationCompositionBlendSteps>;

} // namespace rocks
