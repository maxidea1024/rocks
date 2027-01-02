#pragma once

#include <Base/Guid.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

// 지형의 컴포넌트였던 바닥 하나를 같은 땅의 새 컴포넌트에 잇는 일이다(Docs/Design/Foliage 12.5절).
struct FoliageBaseRebind {
    // 없어진 컴포넌트를 가리키는 줄이다.
    FoliageRowKey row;
    // 새 컴포넌트가 있는 지형(TerrainProxy::terrainGuid)이다.
    Guid terrain{};
};

} // namespace rocks
