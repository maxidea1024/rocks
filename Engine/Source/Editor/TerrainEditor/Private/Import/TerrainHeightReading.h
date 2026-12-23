#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainHeightFile.h>
#include <TerrainTools/Files/TerrainHeightImage.h>

namespace rocks {

// 높이 파일 하나를 읽은 결과다(TerrainHeightReader가 만든다). 오류면 image의 값이 비어 있고
// report에 까닭이 있다.
struct TerrainHeightReading {
    String path{TerrainAllocator()};
    bool flipY = false;
    TerrainFileReport report;
    // 파일의 크기 후보와 바뀌었는지를 답한다.
    TerrainHeightFile file;
    // 고른 크기로 읽은 높이다.
    TerrainHeightImage image;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
