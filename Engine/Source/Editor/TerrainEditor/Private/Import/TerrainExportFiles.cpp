// 한 번에 내보내는 파일들(Docs/Design/Terrain 8.10.6절 TN8e2).
#include "TerrainExportFiles.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainExportPath.h"

#include <Core/Move.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>

namespace rocks {

Result<void> TerrainExportFiles::AddHeights(StringView path,
                                            const TerrainFileFormatRegistry& formats) noexcept {
    TerrainSampleExport<uint16> file;
    if (auto made = MakeTerrainExportPath(path, file.path); !made) {
        return made;
    }

    file.format = formats.FindHeight(file.path.View());
    return heights.TryPushBack(Move(file));
}

Result<void> TerrainExportFiles::AddWeights(StringView path,
                                            const TerrainFileFormatRegistry& formats) noexcept {
    TerrainSampleExport<uint8> file;
    if (auto made = MakeTerrainExportPath(path, file.path); !made) {
        return made;
    }

    file.format = formats.FindWeight(file.path.View());
    return weights.TryPushBack(Move(file));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
