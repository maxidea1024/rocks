#pragma once

#include <Base/Types.h>

namespace rocks {

// 솔버 하나를 돌린 결과다.
enum class IkSolveOutcome : uint8 {
    // 고칠 것이 없었다.
    Unchanged,
    Changed,
    // 결과가 유한하지 않아 버렸다. pose는 그대로다.
    Rejected,
};

} // namespace rocks
