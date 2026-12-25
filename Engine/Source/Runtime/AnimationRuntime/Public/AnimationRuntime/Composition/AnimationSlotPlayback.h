#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <AnimationRuntime/Composition/AnimationCompositionBlendStep.h>
#include <Base/Types.h>

namespace rocks {

struct AnimationCompositionBinding;
struct AnimationCompositionData;

// 슬롯 하나를 쓰는 재생 하나다(Docs/Design/AnimationComposition 7.1절).
struct AnimationSlotPlayback {
    const AnimationCompositionData* composition = nullptr;
    // composition과 평가할 메시의 연결이다.
    const AnimationCompositionBinding* binding = nullptr;
    // 이 슬롯을 쓰는 트랙(AnimationCompositionData::tracks)의 번호다.
    uint32 track = 0;
    // 타임라인 위치(초)다.
    float position = 0.0f;
    // position이 지금 섹션의 끝과 같은지다. 그 자리에서 만나는 다음 세그먼트 대신 이 섹션의 마지막
    // pose를 쓴다.
    bool atSectionEnd = false;
    // 재생 가중이다(0 이상, 유한).
    float weight = 0.0f;
    // 본마다의 가중을 구할 블렌드 단계다(7.3절). 비어 있거나 메시에 있는 프로필(
    // PoseSkeleton::FindBlendProfile)을 쓰는 단계가 없으면 모든 본이 weight를 쓴다. 커브는 재생이
    // 소유하므로 재생기를 바꾸기 전까지만 쓴다.
    AnimationCompositionBlendSteps blendSteps;
    // 재생기의 재생이다. AnimationCompositionPlayer::RootMotion으로 움직임을 찾을 때 쓴다. 평가는
    // 쓰지 않는다.
    AnimationCompositionHandle handle;
};

} // namespace rocks
