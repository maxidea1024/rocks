// 높이나 weight 파일 하나를 읽기(Docs/Design/Terrain 7.9.5절, 8.10.6절).
#include "TerrainSampleReading.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Move.h>

namespace rocks {

template <class TSample>
void TerrainSampleReading<TSample>::Open(platform::FileSystem& files,
                                         TerrainSampleFormatRef<TSample> format) noexcept {
    report = file.Open(files, path.View(), Move(format), flipY);
}

template <class TSample>
void TerrainSampleReading<TSample>::Read(platform::FileSystem& files,
                                         const TerrainFileSize& wanted) noexcept {
    const Span<const TerrainFileSize> sizes = file.Sizes();
    usize chosen = 0;
    for (usize index = 0; index < sizes.Size(); ++index) {
        if (sizes[index] == wanted) {
            chosen = index;
            break;
        }
    }

    image.size = sizes[chosen];
    report.Merge(file.Read(files, chosen, image.values));
}

template struct TerrainSampleReading<uint16>;
template struct TerrainSampleReading<uint8>;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
