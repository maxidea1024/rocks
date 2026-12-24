#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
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
    // 재생기의 재생이다. AnimationCompositionPlayer::RootMotion으로 움직임을 찾을 때 쓴다. 평가는
    // 쓰지 않는다.
    AnimationCompositionHandle handle;
};

} // namespace rocks
