#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시에서 찾은 목표 하나다. 캐릭터마다 달라지지 않는다.
struct FullBodyIkTarget {
    // IkBindContext::goals의 번호다.
    usize goal = 0;
    uint32 bone = 0;
    // 당기는 막대다. 목표의 본의 풀 부모이고, 맨 위 본이 목표의 본이면 그 본이다.
    usize body = 0;
    // 목표의 본에 막대가 있을 수 있으면 그 번호이고, 없으면 −1이다.
    int32 ownBody = -1;
    int32 chainDepth = 0;
    double strengthAlpha = 1.0;
    double pullChainAlpha = 1.0;
    double pinRotation = 1.0;
};

} // namespace rocks
