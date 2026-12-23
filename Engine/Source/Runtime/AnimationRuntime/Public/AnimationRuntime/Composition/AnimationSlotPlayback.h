#pragma once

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
    // 정방향으로 재생해 끝에 닿은 뒤 머물러 있는지다.
    bool heldAtEnd = false;
    // 재생 가중이다(0 이상, 유한).
    float weight = 0.0f;
};

} // namespace rocks
