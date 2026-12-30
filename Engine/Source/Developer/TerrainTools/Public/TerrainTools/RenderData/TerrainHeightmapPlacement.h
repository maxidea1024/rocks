#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>

namespace rocks {

// 공유 heightmap 텍스처 안 component 하나의 자리다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 4).
//
// - textureIndex: 묶음 텍스처 번호(tx + ty · 열 수 — TerrainHeightmapSharing).
// - texelOffset: mip 0에서 component 영역의 왼쪽 위 texel. mip m에서는 texelOffset >> m이다.
// - scaleBias: UE HeightmapScaleBias(1 / U, 1 / V, 오프셋 X / U, 오프셋 Y / V — float).
struct TerrainHeightmapPlacement {
    int32 textureIndex = 0;
    IntVec2 texelOffset;
    Vec4 scaleBias;
};

} // namespace rocks
