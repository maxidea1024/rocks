#pragma once

#include <Base/Types.h>

namespace rocks {

// MapRetargetChains가 짝을 새로 정할 줄이다.
enum class RetargetChainMapRows : uint8 {
    // 짝이 없는 줄만 정한다. 손으로 고른 짝은 그대로다.
    Unmapped,
    All,
};

} // namespace rocks
