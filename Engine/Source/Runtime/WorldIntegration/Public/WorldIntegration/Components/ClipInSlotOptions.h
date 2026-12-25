#pragma once

#include <WorldIntegration/Components/AnimationCompositionBlendOverride.h>

namespace rocks {

// SkeletalMeshComponent::PlayClipInSlot의 설정이다(Docs/Design/AnimationComposition 6.1, 6.10절).
//
// 사용 예:
//   ClipInSlotOptions options;
//   options.loopCount = 2.5f;
//   options.blendOut.time = 0.1f;
//   auto wave = mesh.PlayClipInSlot(waveClip, upperBodySlot, options);
struct ClipInSlotOptions {
    // 블렌드 곡선이 Custom이면 커브가 이미 로드돼 있어야 한다.
    AnimationCompositionBlendOverride blendIn;
    AnimationCompositionBlendOverride blendOut;
    // 재생 배율이다(유한). 음수면 역재생이고, 이때는 startPosition에 끝 쪽 위치를 준다.
    float playRate = 1.0f;
    // 반복 횟수다(0보다 크고 유한). 소수면 나머지만큼 더 재생한다. 1보다 작으면 클립의 일부만
    // 재생한다. 끝없이 반복하려면 재생한 뒤 Default 섹션을 자기 자신에 연결한다
    // (SetNextAnimationCompositionSection).
    float loopCount = 1.0f;
    // 음수면 블렌드 아웃이 재생 끝과 함께 끝나고, 0 이상이면 끝에서 이만큼(초) 앞에서 시작한다.
    // startPosition과 달리 playRate로 나눈 실제 재생 시간이다.
    float blendOutTriggerTime = -1.0f;
    // 반복까지 펼친 타임라인의 시작 위치(초)다. 0 이상이고 재생 길이를 넘지 않는다.
    float startPosition = 0.0f;
};

} // namespace rocks
