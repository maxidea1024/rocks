#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 노드가 부탁하는 관성 블렌드 하나다(Docs/Design/AnimationGraph 15.8절). 자세를 바로 바꾸고, 바꾼
// 순간의 차이를 seconds 동안 줄이게 한다.
struct AnimationInertialRequest {
    // 초이고 0 이상이며 유한하다.
    float seconds = 0.0f;
    // 스켈레톤의 본별 블렌드 프로필이다. 비어 있으면 받는 쪽이 정한다.
    Name boneProfile;
    // 컴포지션이 동작을 바꾸며 부탁한 것이다. 보이지 않는 캐릭터도 이 블렌드는 끝까지 한다.
    bool fromComposition = false;
};

} // namespace rocks
