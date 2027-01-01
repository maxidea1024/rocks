#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Grass/TerrainGrassHoldState.h>

namespace rocks {

// 쥔 자리 하나다. 핸들은 번호로 찾는다.
struct TerrainGrassHoldItem {
    uint64 id = 0;
    // world 자리(cm)다.
    Vec3d location;
    TerrainGrassHoldState state = TerrainGrassHoldState::Loading;
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks
