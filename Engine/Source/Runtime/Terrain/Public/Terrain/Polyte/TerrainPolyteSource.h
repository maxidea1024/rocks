#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>

namespace rocks {

struct TerrainComponentEditData;

// Polyte 메시의 재료가 되는 component 하나다(Docs/Design/Terrain 16.3절). 에디터 데이터 빌드에만
// 있다.
struct ROCKS_TERRAIN_API TerrainPolyteSource {
    // component의 칸(sectionBase ÷ componentSizeQuads)이다.
    IntVec2 cell{};
    // 병합이 끝난 편집 소스다. null이면 안 된다. 쓰는 동안 살아 있어야 한다.
    const TerrainComponentEditData* data = nullptr;

    // 정점마다의 구멍 weight다(정점 격자의 행 우선). 구멍을 칠하지 않았거나 모두 0이면 빈
    // span이다. data가 사는 동안 유효하다.
    Span<const uint8> HoleWeights() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
