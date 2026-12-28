#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Terrain/Edit/TerrainEditDataOwner.h>

namespace rocks {

// component 편집 소스 byte의 앞부분이다(Docs/Design/Terrain 2.3절). 뒤의 값을 읽지 않고 어느 자리의
// component인지 안다.
//
// 사용 예:
//   auto header = TerrainEditDataFormat::TryReadHeader(row.head.View());
//   if (header && header.Value().owner.terrainGuid == terrain) { ... }
struct TerrainEditDataHeader {
    // component 한 변의 quad 수다.
    int32 componentSizeQuads = 0;
    // 판 7보다 앞선 byte와 주인을 모르고 쓴 byte는 빈 값이다.
    TerrainEditDataOwner owner;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
