#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBlendPhase.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <WorldIntegration/Components/AnimationCompositionBlendOverride.h>

namespace rocks {

// 이미 진행 중인 재생을 이어받을 때의 상태다(Docs/Design/AnimationComposition 6.1절). 네트워크에
// 늦게 접속한 쪽이 쓴다. FindAnimationComposition과 CopyAnimationCompositionLinkOverrides로 얻은
// 값을 옮기면 같은 위치와 가중에서 이어진다.
struct AnimationCompositionResume {
    bool paused = false;
    AnimationCompositionBlendPhase phase = AnimationCompositionBlendPhase::In;
    // 마지막으로 시작한 블렌드다. easing이 Custom인데 customCurve가 비어 있으면 에셋의 같은 방향
    // 블렌드에 있는 커브를 쓴다.
    AnimationCompositionBlendOverride blend;
    // 그 블렌드를 시작한 가중(0~1)이다.
    float blendFrom = 0.0f;
    // 그 블렌드를 시작하고 지난 시간(초, 0 이상)이다.
    double blendElapsed = 0.0;
    // 재생 중에 바꾼 섹션 연결이다. 재생 함수를 부르는 동안만 살아 있으면 된다.
    Span<const AnimationCompositionLink> linkOverrides{};
    // 재생할 때 덮어쓴 값이다. 없으면 에셋 값이다.
    Optional<bool> autoBlendOut;
};

} // namespace rocks
