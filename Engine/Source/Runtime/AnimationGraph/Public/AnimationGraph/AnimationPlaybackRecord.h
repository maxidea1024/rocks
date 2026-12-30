#pragma once

#include <Base/Types.h>

namespace rocks {

class AnimationBlendPlayback;
class AnimationClipPlayback;
class AnimationGraphUnit;

// 이번 갱신에서 진행할 재생 하나다(Docs/Design/AnimationGraph 14.6절). clip과 blend 가운데 하나만
// 있다.
struct AnimationPlaybackRecord {
    AnimationClipPlayback* clip = nullptr;
    AnimationBlendPlayback* blend = nullptr;
    // 재생을 가진 pose 노드가 있는 실행 단위와 그 안의 번호다. 자료와 가중을 여기에서 읽는다.
    AnimationGraphUnit* unit = nullptr;
    uint32 node = 0;
};

} // namespace rocks
