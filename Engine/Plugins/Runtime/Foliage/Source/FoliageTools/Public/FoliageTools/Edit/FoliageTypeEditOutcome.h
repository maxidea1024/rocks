#pragma once

#include <Base/Types.h>

namespace rocks {

// 종류를 한꺼번에 고친 결과다(FoliageTypeEdits.h).
struct FoliageTypeEditOutcome {
    usize changed = 0;
    // 고칠 수 없는 레벨에 있어 그대로 둔 수다.
    usize refusedByLevel = 0;
};

} // namespace rocks
