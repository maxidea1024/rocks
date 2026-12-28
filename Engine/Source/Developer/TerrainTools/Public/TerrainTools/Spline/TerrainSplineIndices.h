#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// TerrainSplineEdit의 번호로 적은 점과 segment들이다(Docs/Design/Terrain 8.12.5절). 고른 순서다.
struct TerrainSplineIndices {
    Array<uint32> points{TerrainAllocator()};
    Array<uint32> segments{TerrainAllocator()};

    bool IsEmpty() const noexcept {
        return points.IsEmpty() && segments.IsEmpty();
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
