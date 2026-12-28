#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Display/TerrainBrushShape.h>

namespace rocks {

// 원형 붓이다(Docs/Design/Terrain 8.1절과 8.9.2절 — UE FLandscapeBrushCircle). 가운데는 1이고
// 감쇠 폭에서 0으로 줄어든다. 화면에 보이는 붓(TerrainBrushDisplay)과 같은 값을 쓴다.
//
// 사용 예:
//   TerrainCircleBrush circle;
//   circle.radius = brushRadius / scaleX;   // cm를 정점 수로 바꾼다
//   circle.falloff = 0.5f;
//   auto made = circle.Evaluate(positions, extent, brush);
struct ROCKS_TERRAINTOOLS_API TerrainCircleBrush {
    // 한 번에 쓰는 자리의 상한이다. 넘으면 양 끝을 넣어 고르게 줄인다.
    static constexpr usize MaxPositions = 10;

    // 바깥 반경이다(정점 단위).
    float radius = 1.0f;
    // 반경 가운데 값이 줄어드는 바깥 부분의 비율(0–1)이다.
    float falloff = 0.5f;
    TerrainBrushShape shape = TerrainBrushShape::Smooth;

    // 가운데에서 distance(정점 단위)만큼 떨어진 정점의 값이다.
    float ValueAt(float distance) const noexcept;

    // positions의 자리마다 만든 값의 큰 쪽을 out에 쓴다. extent는 지형의 정점 사각형이고(max는 들지
    // 않는다) 그 밖은 자른다. 덮는 정점이 없으면 out은 빈다. 오류: 유한하지 않은 자리, 0 이하이거나
    // 유한하지 않은 반경, 0–1 밖의 감쇠는 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Evaluate(Span<const TerrainBrushPosition> positions, const IntRect& extent,
                          TerrainBrushValues& out) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
