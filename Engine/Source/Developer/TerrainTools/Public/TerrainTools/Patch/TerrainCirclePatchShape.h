#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 원 패치를 지형 정점 공간으로 굳힌 값이다(Docs/Design/Terrain 15.5절). 길이의 단위는 정점
// 간격이다.
//
// 사용 예:
//   const TerrainCirclePatchShape shape{Vec2d(20.0, 30.0), 8.0, 4.0};
//   const float edge = shape.AlphaAt(30, 30);   // 원에서 2칸 밖 → 0.5
struct ROCKS_TERRAINTOOLS_API TerrainCirclePatchShape {
    // UE CircleHeightPatchPS의 falloff 하한이다.
    static constexpr double MinimumFalloff = 1.0e-4;

    Vec2d center;
    double radius = 0.0;
    double falloff = 0.0;

    // 정점 (x, y)의 alpha다. 원 안은 1이고 falloff를 지나면 0이다.
    float AlphaAt(int32 x, int32 y) const noexcept;

    // 정점이 원 안(가장자리 포함)인지다. 구멍은 감쇠가 없다.
    bool Contains(int32 x, int32 y) const noexcept;
};

} // namespace rocks
