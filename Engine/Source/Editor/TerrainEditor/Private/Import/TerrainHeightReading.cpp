// 높이 파일 하나를 읽기(Docs/Design/Terrain 7.9.5절).
#include "TerrainHeightReading.h"

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>

namespace rocks {

void TerrainHeightReading::Open(platform::FileSystem& files,
                                TerrainHeightFormatRef format) noexcept {
    report = file.Open(files, path.View(), Move(format), flipY);
}

void TerrainHeightReading::Read(platform::FileSystem& files,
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
    report.Merge(file.Read(files, chosen, image.heights));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
