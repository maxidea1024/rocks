#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// HLOD 셀에 든 HlodActor 하나와 그것이 대신하는 셀이다(Docs/Design/Hlod 5.3절).
struct HlodCellSource {
    // HlodActor의 entity다.
    Guid actor;
    // 대신하는 셀의 번호다(LevelAsset::streamingCells의 원소 번호). 이 HLOD 셀보다 앞에 있다.
    uint32 sourceCell = 0;
};

} // namespace rocks
