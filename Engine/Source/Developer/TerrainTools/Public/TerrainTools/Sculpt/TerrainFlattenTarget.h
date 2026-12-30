#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

struct TerrainHeightGrid;

// Flatten이 맞추는 높이다(Docs/Design/Terrain 8.9.2절). 수평면이거나, 고른 자리의 기울기를 따르는
// 평면이다.
//
// 사용 예:
//   const auto flat =
//   TerrainFlattenTarget::FromHeight(TerrainHeightCodec::FromLocalHeight(200.0f)); const auto
//   sloped = TerrainFlattenTarget::FromVertices(grid, Vec2d(12.3, 40.7), true);
struct ROCKS_TERRAINTOOLS_API TerrainFlattenTarget {
    // 수평면의 높이다.
    uint16 height = TerrainHeightCodec::DefaultHeight;
    // 참이면 normal과 planeDistance의 평면을 쓴다.
    bool isSloped = false;
    // 단위 법선이다. X와 Y는 정점, Z는 16 bit 높이 단위다.
    Vec3d normal{0.0, 0.0, 1.0};
    // normal · p + planeDistance = 0이다.
    double planeDistance = 0.0;

    static TerrainFlattenTarget FromHeight(uint16 height) noexcept;

    // position을 둘러싼 네 정점에서 높이를 bilinear로 읽는다. isSloped면 그 자리의 기울기도 잡는다.
    // position은 grid 안이고 grid는 한 변이 정점 둘 이상이어야 한다(계약).
    static TerrainFlattenTarget FromVertices(const TerrainHeightGrid& grid, const Vec2d& position,
                                             bool isSloped) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
