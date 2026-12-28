#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainExportFiles.h"

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainRegionGrid.h>

namespace rocks {

// 지형 전체를 파일로 내보내기 한 번이다(Docs/Design/Terrain 8.9.8절, 8.10.6절, 9.8.6절).
struct TerrainExportRequest {
    // region마다 파일을 나누면 files의 이름에 타일의 자리가 붙는다(TerrainExportTiles::MakePath).
    // image는 비어 있다.
    TerrainExportFiles files;
    // files.weights마다의 칠 layer다. 차례와 수가 같다.
    Array<AssetId> layers{TerrainAllocator()};
    // region이 있는 격자면 칸마다 파일 하나다. 아니면 전체가 파일 하나다.
    TerrainRegionGrid grid;
    // 타일의 세로 번호를 아래에서부터 센다. 가져올 때의 같은 값과 짝이다. 파일 하나면 뜻이 없다.
    bool flipY = false;
    // 참이면 대상의 edit layer 하나의 값이고, 거짓이면 모든 layer를 병합한 값이다.
    bool usesLayer = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
