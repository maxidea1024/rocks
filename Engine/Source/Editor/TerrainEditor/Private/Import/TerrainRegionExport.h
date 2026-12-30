#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// Copy/Paste 상자의 복사본을 내보낼 파일들이다(Docs/Design/Terrain 8.10.6절 TN8e4). 편집 모드가
// 항목을 채우고(CollectRegionExport), 패널이 항목마다 파일을 묻고, 모드가 쓴다(ExportRegionFiles).
struct TerrainRegionExport {
    // 파일 하나로 나가는 것이다.
    struct Item {
        // 칠 layer면 처음 파일 이름이고, 높이면 비어 있다.
        String name{TerrainAllocator()};
        // 고른 파일이다. 아직 고르지 않았으면 비어 있다.
        String path{TerrainAllocator()};
        // 높이면 null이다.
        AssetId layerInfo;
    };

    // 항목을 채운 때의 복사본이다. 파일을 묻는 동안 바뀌었으면 쓰지 않는다.
    Guid clipId;
    // 높이가 처음이고, 칠이 있는 layer가 복사본의 차례로 온다. 복사본이 없으면 비어 있다.
    Array<Item> items{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
