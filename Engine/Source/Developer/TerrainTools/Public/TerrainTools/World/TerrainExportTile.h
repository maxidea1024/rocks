#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>

namespace rocks {

// 지형을 나눠 내보낼 때의 파일 하나다(Docs/Design/Terrain 9.8.6절).
struct TerrainExportTile {
    // 파일 이름의 번호다. (0, 0)이 지형의 시작이 든 region 칸이다.
    IntVec2 position;
    // 담는 정점이다(지형 정점 좌표, max는 들지 않는다).
    IntRect vertices;
};

} // namespace rocks
