#pragma once

namespace rocks {

// component의 네 변 가운데 skirt를 두는 변이다(Docs/Design/Terrain 16.4절). 같은 묶음의 이웃이
// 없는 변이다.
struct TerrainPolyteSkirtSides {
    bool minX = false;
    bool maxX = false;
    bool minY = false;
    bool maxY = false;
};

} // namespace rocks
