#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>

namespace rocks {

// 텍스처 패치의 사각형과 가장자리 감쇠다(Docs/Design/Terrain 15.5절 — UE
// LandscapeTexturePatchPS.usf의 GetFalloffAlpha). 텍스처의 해상도에 따라 달라지므로 텍스처마다
// 하나다.
//
// 사용 예(정점 0–10에 걸친 사각형, 가장자리 2칸의 감쇠):
//   TerrainTexturePatchShape shape;
//   shape.uv = TerrainPatchUvMapping{Vec2d(0.0, 0.0), Vec2d(0.1, 0.0), Vec2d(0.0, 0.1)};
//   shape.size = Vec2d(10.0, 10.0);
//   shape.falloff = 2.0;
//   const double alpha = shape.AlphaAt(1, 5);   // cos²(π / 4) = 0.5
struct ROCKS_TERRAINTOOLS_API TerrainTexturePatchShape {
    // 정점 → 반 texel 테두리까지 든 사각형의 0–1이다.
    TerrainPatchUvMapping uv;
    // 그 사각형의 크기다(컴포넌트의 scale을 곱하기 전).
    Vec2d size;
    // 바꾸지 않는 테두리의 폭이다(uv). 반 texel이다.
    Vec2d border;
    // 감쇠 거리다(size와 같은 단위).
    double falloff = 0.0;
    // 참이면 모서리가 둥근 사각형, 거짓이면 원이다.
    bool isRectangle = true;

    // 정점 (x, y)의 alpha(0–1)다.
    double AlphaAt(int32 x, int32 y) const noexcept;
};

} // namespace rocks
