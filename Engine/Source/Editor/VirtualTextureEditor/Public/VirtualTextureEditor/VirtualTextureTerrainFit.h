#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks::editor {

// 지형의 정점 격자다. 축은 지형의 것이고 길이는 cm다.
struct VirtualTextureTerrainGrid {
    // 정점 하나의 자리다. 어느 정점이어도 된다.
    Vec2d origin;
    // 칸 하나의 크기다(지형의 배율 — 부호를 보지 않는다).
    Vec2d quadSize;
    // 지형의 칸 수다.
    IntVec2 quadCount;
};

// FitVirtualTextureToTerrain의 결과다.
struct VirtualTextureTerrainFit {
    // 볼륨의 가장 작은 구석과 크기다(X와 Y).
    Vec2d corner;
    Vec2d size;
    // 볼륨이 상자를 다 덮는지다. 거짓이면 타일 수가 모자란다.
    bool coversBounds = false;
    // 모든 정점에 texel이 있는지다. 거짓이면 texel이 칸보다 커서 정점을 건너뛴다.
    bool hasTexelPerVertex = false;
};

// 가상 텍스처의 texel 가운데가 지형의 정점에 오도록 볼륨의 X와 Y를
// 정한다(Docs/Design/VirtualTexture 9.1.1절). 높이나 위치를 담는 가상 텍스처가 쓴다. 다 덮을 수
// 없으면 정점마다 texel이 있는 가장 큰 볼륨을 준다.
//
// bounds는 덮을 상자이고 축과 원점이 grid와 같다. quadSize의 두 축은 0이 아니고 quadCount는 1
// 이상이어야 한다.
//
// 사용 예:
//   const VirtualTextureTerrainFit fit = FitVirtualTextureToTerrain(
//       bounds, {.origin = {0.0, 0.0}, .quadSize = {100.0, 100.0}, .quadCount = {504, 504}},
//       texture.Values());
//   if (!fit.coversBounds) { /* Tile Count를 올리라고 알린다 */ }
ROCKS_VIRTUALTEXTUREEDITOR_API VirtualTextureTerrainFit
FitVirtualTextureToTerrain(const Box<double>& bounds, const VirtualTextureTerrainGrid& grid,
                           const RuntimeVirtualTextureValues& values) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
