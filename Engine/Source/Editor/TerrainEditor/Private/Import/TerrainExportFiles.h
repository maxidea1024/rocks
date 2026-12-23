#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// 쓸 파일 하나다. format은 쓸 수 있는 것이어야 한다.
template <class TSample>
struct TerrainSampleExport {
    String path{TerrainAllocator()};
    TerrainSampleFormatRef<TSample> format;
    TerrainSampleImage<TSample> image;
};

// 한 번에 내보내는 파일들이다(Docs/Design/Terrain 8.10.6절 TN8e2). 높이, weight의 차례로 쓴다.
struct TerrainExportFiles {
    usize Count() const noexcept {
        return heights.Size() + weights.Size();
    }

    Array<TerrainSampleExport<uint16>> heights{TerrainAllocator()};
    Array<TerrainSampleExport<uint8>> weights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
