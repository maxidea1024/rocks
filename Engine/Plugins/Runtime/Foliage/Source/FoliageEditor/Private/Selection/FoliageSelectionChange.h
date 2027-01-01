#pragma once

#include <Base/Types.h>

namespace rocks {

// 고른 것에 새 식생들을 섞는 방법이다.
enum class FoliageSelectionChange : uint8 {
    // 새 것만 남긴다.
    Replace,
    // 더한다.
    Add,
    // 뺀다.
    Remove,
    // 있으면 빼고 없으면 더한다.
    Toggle
};

} // namespace rocks
