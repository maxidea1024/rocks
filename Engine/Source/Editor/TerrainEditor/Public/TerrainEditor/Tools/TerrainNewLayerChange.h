#pragma once

#include <Core/Text/StringView.h>
#include <TerrainEditor/Tools/TerrainNewLayerValues.h>

namespace rocks {

// TerrainToolDocument::SetNewLayers가 바꿀 칠 layer 하나다. 글은 빌린다.
struct TerrainNewLayerChange {
    StringView layer = {};
    TerrainNewLayerValues values = {};
};

} // namespace rocks
