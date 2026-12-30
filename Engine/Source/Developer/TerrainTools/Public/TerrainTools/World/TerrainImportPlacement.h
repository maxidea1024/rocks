#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/World/TerrainImportTransform.h>

namespace rocks {

// 높이 파일을 지형의 어디에 어떻게 놓을지다(Docs/Design/Terrain 8.9.8절).
struct ROCKS_TERRAINTOOLS_API TerrainImportPlacement {
    TerrainImportTransform transform = TerrainImportTransform::Expand;
    // 파일의 첫 값이 놓이는 정점이다(지형의 정점 좌표). Resample이면 보지 않는다.
    IntVec2 position{};

    // size의 파일이 바꾸는 정점의 사각형(max는 들지 않는다)이다. extent는 지형의 정점
    // 사각형이다. Original은 파일이 덮는 곳이고 지형에 닿지 않으면 비어 있다. 나머지는 extent다.
    IntRect TargetRect(const TerrainFileSize& size, const IntRect& extent) const noexcept;
};

} // namespace rocks
