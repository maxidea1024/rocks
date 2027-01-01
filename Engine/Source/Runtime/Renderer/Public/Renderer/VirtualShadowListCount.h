#pragma once

#include <Base/Types.h>

namespace rocks::render {

// GPU가 만든 목록 하나의 수가 적힌 자리와 그 목록의 용량이다. 수는 넣으려 한 것이라 용량을 넘을 수
// 있다.
struct VirtualShadowListCount {
    // 세는 버퍼의 word 번호다.
    uint32 word = 0;
    uint32 limit = 0;
};

} // namespace rocks::render
