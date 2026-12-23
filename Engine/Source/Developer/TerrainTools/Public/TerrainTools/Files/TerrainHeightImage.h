#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

// 높이 한 장이다. 행 우선이고 32768이 높이 0이다. 높이 파일과 지형 사이에서 오간다.
struct TerrainHeightImage {
    TerrainFileSize size;
    Array<uint16> heights{TerrainAllocator()};

    // 크기가 상한 안이고 값의 수가 크기와 맞는지다.
    bool IsValid() const noexcept {
        return size.IsValid() && heights.Size() == size.Count();
    }
};

} // namespace rocks
