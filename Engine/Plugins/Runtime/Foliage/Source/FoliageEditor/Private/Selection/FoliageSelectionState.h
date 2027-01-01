#pragma once

#include "FoliageSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 편집 World 하나에서 지금 고른 것이다(Docs/Design/Foliage 11.4절). FoliageEditorWorldService와
// 되돌리기 단계가 나눠 쥔다. 모드를 끈 뒤에도 되돌리기가 바꾼다.
struct FoliageSelectionState {
    FoliageSelection current;
    // current가 바뀔 때마다 커진다. 윤곽과 패널이 다시 읽을 때를 안다.
    uint64 revision = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
