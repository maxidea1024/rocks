#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// flame chart 구간의 자리다(트랙·깊이·그 깊이 배열의 번호).
struct FlameSelection {
    usize track = 0;
    usize depth = 0;
    usize index = 0;
    bool operator==(const FlameSelection&) const noexcept = default;
};

} // namespace rocks::ui
