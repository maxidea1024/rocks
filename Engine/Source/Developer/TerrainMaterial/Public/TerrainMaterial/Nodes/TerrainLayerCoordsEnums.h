#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Terrain.LayerCoords 노드 속성의 enum이다(Docs/Design/Terrain 14.6.3절). 저장 형식이라 값을 바꾸지
// 않는다.
namespace rocks {

// 지형의 어느 평면으로 좌표를 만드는가다(UE ETerrainCoordMappingType).
ROCKS_ENUM()
enum class TerrainCoordMappingType : uint8 {
    // XY와 같다.
    Auto = 0,
    XY = 1,
    XZ = 2,
    YZ = 3
};

// 변환하지 않고 그대로 낼 정점 좌표다(UE ELandscapeCustomizedCoordType).
ROCKS_ENUM()
enum class TerrainCustomUvType : uint8 {
    // mappingType과 변환을 쓴다.
    None = 0,
    CustomUv0 = 1,
    CustomUv1 = 2,
    CustomUv2 = 3,
    // weightmap을 읽는 좌표다.
    WeightmapUv = 4
};

} // namespace rocks
