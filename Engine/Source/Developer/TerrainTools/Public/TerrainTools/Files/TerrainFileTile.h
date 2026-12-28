#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 타일로 나눈 파일 하나의 경로와 자리다. (0, 0)이 왼쪽 위다.
struct TerrainFileTile {
    String path{TerrainAllocator()};
    IntVec2 position;
};

} // namespace rocks
