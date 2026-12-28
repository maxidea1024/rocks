#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// grass 인스턴스의 크기를 고르는 방식이다(Docs/Design/Terrain 6.8.1절 — UE EGrassScaling).
//
// 사용 예: variety.scaling = TerrainGrassScaling::LockXY;   // 굵기는 같이, 높이는 따로
ROCKS_ENUM()
enum class TerrainGrassScaling : uint8 {
    // 세 축이 같은 배율이다. scaleX 범위에서 하나를 고른다.
    Uniform,
    // 축마다 따로 고른다.
    Free,
    // X와 Y가 같은 배율이고(scaleX) Z만 따로 고른다.
    LockXY
};

} // namespace rocks
