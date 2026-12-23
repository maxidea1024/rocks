#pragma once

#include <Base/Types.h>

namespace rocks {

// 바뀐 높이 파일을 다시 읽은 뒤에 이어서 할 일이다(Docs/Design/Terrain 7.9.6절과 8.9.8절).
enum class TerrainAfterReading : uint8 {
    None,
    // 새 지형을 만든다.
    Create,
    // 대상 지형에 넣는다.
    Import
};

} // namespace rocks
