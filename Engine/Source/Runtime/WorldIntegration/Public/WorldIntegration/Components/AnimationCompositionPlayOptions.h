#pragma once

#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <WorldIntegration/Components/AnimationCompositionBlendOverride.h>
#include <WorldIntegration/Components/AnimationCompositionResume.h>

namespace rocks {

// SkeletalMeshComponent::PlayAnimationComposition의 설정이다(Docs/Design/AnimationComposition
// 6.1절).
//
// 사용 예:
//   AnimationCompositionPlayOptions options;
//   options.playRate = 1.5f;
//   options.startSection = loopName;
//   auto attack = mesh.PlayAnimationComposition(attackAsset, options);
struct AnimationCompositionPlayOptions {
    // 재생 배율이다(유한). 음수면 역재생이다. 에셋의 rateScale을 곱한 값도 유한해야 한다.
    float playRate = 1.0f;
    // 비어 있으면 startPosition이 있는 섹션, 둘 다 없으면 첫 섹션이다.
    Name startSection;
    // 타임라인 위치(초)다. 없으면 섹션의 시작이다. startSection도 주면 그 섹션 안이어야 한다.
    Optional<float> startPosition;
    // 같은 슬롯 그룹의 다른 재생을 끊을지다.
    bool stopOthersInGroup = true;
    // 없으면 에셋의 블렌드 인이다. resume이 있으면 비워야 한다.
    Optional<AnimationCompositionBlendOverride> blendIn;
    // 끝에서 스스로 블렌드 아웃할지다. 거짓이면 끝의 자세로 머물며 정지를 기다린다. 없으면 에셋
    // 값이다. resume이 있으면 비우고 resume의 것을 쓴다.
    Optional<bool> autoBlendOut;
    Optional<AnimationCompositionResume> resume;
};

} // namespace rocks
