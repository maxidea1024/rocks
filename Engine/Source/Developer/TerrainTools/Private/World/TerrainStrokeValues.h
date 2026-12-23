#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

class TerrainInfo;
class World;
struct TerrainSculptValues;
struct TerrainStrokeBrush;

// 붓 도구들(높이, 구멍, 선택 영역)이 한 번 적용할 때 함께 쓰는 앞부분이다(Docs/Design/Terrain
// 8.9.6절): 지형의 자리와 정점마다의 붓 값.
struct TerrainStrokeValues {
    // Evaluate가 성공하면 있다.
    Optional<TerrainBrushSpace> space;
    // 덮는 정점이 없으면 비어 있다.
    TerrainBrushValues amounts;

    // 붓 값을 만든다. appliesRegion이면 values의 설정대로 선택 영역의 mask를 곱한다. 오류: 유효하지
    // 않은 설정, 자리(0–1 밖의 압력도), 붓이나 폭이 없는 지형은 InvalidArgument, 지형이 없으면
    // NotFound, 할당 실패 OutOfMemory.
    Result<void> Evaluate(World& world, const Guid& terrainGuid, const TerrainSculptValues& values,
                          const TerrainStrokeBrush& brush,
                          Span<const TerrainBrushPosition> positions, bool appliesRegion) noexcept;

    // 붓 값이 0보다 큰 정점을 가진 component를 행 우선 순서로 out에 담는다(먼저 비운다). Evaluate가
    // 성공한 뒤에 부른다(계약). 오류: 할당 실패(out은 빈다).
    Result<void> FindComponents(Array<ObjectHandle>& out) const noexcept;

    // vertex를 가진 component가 있는지다. 칸 경계의 정점은 이웃 칸도 갖는다.
    static bool HasVertex(const TerrainInfo& info, IntVec2 vertex) noexcept;

    // vertex를 들이도록 rect(max는 들지 않는다)를 넓힌다.
    static void Include(IntRect& rect, IntVec2 vertex) noexcept;

    // 두 사각형을 모두 넣는 사각형이다. 빈 것은 세지 않는다.
    static IntRect Unite(const IntRect& left, const IntRect& right) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
