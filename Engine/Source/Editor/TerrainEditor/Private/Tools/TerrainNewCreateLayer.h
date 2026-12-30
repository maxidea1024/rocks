#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// TerrainNewCreate::Run이 지형의 목록에 넣을 칠 layer 하나다(Docs/Design/Terrain 8.10.6절 TN8e3).
struct TerrainNewCreateLayer {
    Name name{};
    // null이면 layer만 만든다.
    AssetId layerInfo{};
    // 처음 edit layer에 칠할 weight다. null이면 칠하지 않는다. 크기는 지형과 달라도 된다. 있으면
    // layerInfo도 있어야 한다. Run 동안만 빌린다.
    const TerrainWeightImage* weights = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
