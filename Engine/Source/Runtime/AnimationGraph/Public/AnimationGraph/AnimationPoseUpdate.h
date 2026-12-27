#pragma once

#include <AnimationGraph/AnimationPoseSync.h>
#include <Core/Optional.h>

namespace rocks {

// 입력의 pose를 갱신할 때 고르는 것이다(AnimationUpdateContext::UpdatePose).
struct AnimationPoseUpdate {
    // 이 노드가 받은 root motion 가운데 입력에 줄 비율이다. 비우면 가중의 비율과 같다.
    Optional<float> rootMotion;
    // 참이면 섞기에서 밀려나는 가지다. 여기에서 나온 이벤트에 표시가 남는다.
    bool inactive = false;
    // 거짓이면 시간만 진행하고 pose를 만들지 않는다. evaluate에서 이 입력을 읽지 못한다.
    bool evaluate = true;
    // 아래의 재생이 쓸 동기 그룹이다. 비우면 이 노드가 받은 것을 그대로 넘긴다.
    Optional<AnimationPoseSync> sync;
};

} // namespace rocks
