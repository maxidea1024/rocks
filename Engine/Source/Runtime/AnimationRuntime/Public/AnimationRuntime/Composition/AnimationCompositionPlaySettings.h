#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlayBlend.h>
#include <AnimationRuntime/Composition/AnimationCompositionBlendPhase.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks {

// 이미 진행 중인 재생을 이어받을 때의 상태다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionPlayResume {
    bool paused = false;
    AnimationCompositionBlendPhase phase = AnimationCompositionBlendPhase::In;
    // 마지막으로 시작한 블렌드다. easing이 Custom인데 customCurve가 비어 있으면 에셋의 같은 방향
    // 블렌드에 있는 커브를 쓴다. 에셋의 곡선도 Custom일 때만이고, 아니면 오류다.
    AnimationCompositionPlayBlend blend;
    // 그 블렌드를 시작한 가중(0~1)이다.
    float blendFrom = 0.0f;
    // 그 블렌드를 시작하고 지난 시간(초, 0 이상)이다.
    double blendElapsed = 0.0;
    // 재생 중에 바꾼 섹션 연결이다. Play를 부르는 동안만 살아 있으면 된다.
    Span<const AnimationCompositionLink> linkOverrides{};
    // 재생할 때 덮어쓴 값이다. 없으면 에셋 값이다.
    Optional<bool> autoBlendOut;
};

// AnimationCompositionPlayer::Play의 설정이다.
struct AnimationCompositionPlaySettings {
    // 재생 배율이다. 음수면 역재생이다.
    float playRate = 1.0f;
    // 비어 있으면 startPosition이 있는 섹션, 둘 다 없으면 첫 섹션이다.
    Name startSection;
    // 타임라인 위치(초)다. 없으면 섹션의 시작이다.
    Optional<float> startPosition;
    // 같은 슬롯 그룹의 다른 재생을 끊을지다.
    bool stopOthersInGroup = true;
    // 없으면 에셋의 블렌드 인이다. resume이 있으면 비워야 한다.
    Optional<AnimationCompositionPlayBlend> blendIn;
    // 끝에서 스스로 블렌드 아웃할지다. 거짓이면 끝의 자세로 머물며 정지를 기다린다. 없으면 에셋
    // 값이다. resume이 있으면 비우고 resume의 것을 쓴다.
    Optional<bool> autoBlendOut;
    Optional<AnimationCompositionPlayResume> resume;
};

} // namespace rocks
