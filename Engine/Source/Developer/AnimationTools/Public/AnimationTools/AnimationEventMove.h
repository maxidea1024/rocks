#pragma once

#include <Base/Types.h>

namespace rocks {

// 옮길 이벤트와 갈 트랙이다(Docs/Design/AnimationComposition 13.16.3절). 찾기로 줄을 거르면 화면의
// 한 줄이 트랙 하나가 아니므로 이벤트마다 갈 곳을 적는다.
struct AnimationEventMove {
    uint32 event = 0;
    int32 track = 0;
};

} // namespace rocks
