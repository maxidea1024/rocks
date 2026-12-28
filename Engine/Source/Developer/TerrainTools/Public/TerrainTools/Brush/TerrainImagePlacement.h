#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 붓 그림이 지형 위에 놓인 자리다(Docs/Design/Terrain 8.9.4절). 정점 좌표를 그림의 texel 좌표로
// 바꾸는 식 하나이고, 적용(TerrainImageBrush)과 화면 표시(TerrainBrushDisplay)가 같은 값을 쓴다.
// 각도는 모두 라디안이다.
//
// 사용 예:
//   const TerrainImagePlacement stamp =
//       TerrainImagePlacement::Stamp(image->Size(), center, radius, angle);
//   const Vec2d texel = stamp.TexelAt(Vec2d(120.0, 64.0));
struct ROCKS_TERRAINTOOLS_API TerrainImagePlacement {
    // 그림의 크기(texel)다.
    IntVec2 size{1, 1};
    // 붓 가운데의 정점 좌표와 그 자리의 texel이다.
    Vec2d center{};
    Vec2d texel{};
    // 정점 하나를 X와 Y로 옮길 때 texel이 움직이는 양이다.
    Vec2d axisX{1.0, 0.0};
    Vec2d axisY{0.0, 1.0};
    // 그림을 되풀이하는지다. 아니면 그림 밖의 정점은 값이 없다.
    bool repeats = false;

    // Alpha 붓: 네 귀퉁이가 반경 radius(정점)의 원에 닿게 그림을 놓고 angle만큼 돌린다.
    static TerrainImagePlacement Stamp(IntVec2 size, const Vec2d& center, double radius,
                                       double angle) noexcept;

    // 지형의 정점에 붙인 Pattern 붓: 정점 (0, 0)에서 시작해 texel마다 verticesPerTexel 정점으로
    // 깔고, 그림 크기에 대한 비율 pan만큼 밀고 돌린다.
    static TerrainImagePlacement Tiled(IntVec2 size, const Vec2d& center, double verticesPerTexel,
                                       double angle, const Vec2d& pan) noexcept;

    // origin(정점 좌표)에서 시작하는 Pattern 붓: 그림의 세로가 repeatVertices 정점을 덮는다.
    // centersOnOrigin이면 그림의 가운데가 origin이다.
    static TerrainImagePlacement TiledFrom(IntVec2 size, const Vec2d& center, const Vec2d& origin,
                                           double repeatVertices, double angle,
                                           bool centersOnOrigin) noexcept;

    // 정점 자리의 texel이다. repeats라도 나머지를 구하지 않은 값이다.
    Vec2d TexelAt(const Vec2d& vertex) const noexcept {
        return texel + axisX * (vertex.x - center.x) + axisY * (vertex.y - center.y);
    }

    // texel에 그림의 값이 있는지다. 되풀이하지 않는 그림은 끝 texel의 가운데까지다(UE).
    bool Covers(const Vec2d& at) const noexcept {
        return repeats || (at.x >= 0.0 && at.y >= 0.0 && at.x <= static_cast<double>(size.x - 1) &&
                           at.y <= static_cast<double>(size.y - 1));
    }

    // texel 한 축을 0 이상 size 미만으로 감는다.
    static double Wrap(double texel, int32 size) noexcept;

    friend bool operator==(const TerrainImagePlacement&,
                           const TerrainImagePlacement&) noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
