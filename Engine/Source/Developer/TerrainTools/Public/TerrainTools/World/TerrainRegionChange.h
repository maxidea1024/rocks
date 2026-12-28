#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 선택 영역에 쓸 새 값이다(EvaluateTerrainRegion이 만든다).
struct TerrainRegionChange {
    // 정점 사각형이다(max는 들지 않는다). 달라지는 정점이 없으면 비어 있다.
    IntRect rect;
    // rect의 값(0–1)이고 행 우선(y 바깥)이다. TerrainSelection::WriteRegion에 그대로 준다.
    Array<float> values{TerrainAllocator()};

    bool IsEmpty() const noexcept {
        return values.IsEmpty();
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
