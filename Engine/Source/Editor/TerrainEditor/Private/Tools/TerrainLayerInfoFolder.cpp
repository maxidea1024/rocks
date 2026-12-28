// 새 layer info를 두는 폴더의 지금 설정(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainLayerInfoFolder.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>

namespace rocks {

Result<TerrainLayerInfoFolder> TerrainLayerInfoFolder::Read(const TerrainToolDocument& document,
                                                            Allocator& allocator) noexcept {
    using Folder = Result<TerrainLayerInfoFolder>;
    TerrainLayerInfoFolder folder(allocator);
    Result<void> copied = Result<void>::Success();
    {
        auto borrow = document.Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        if (settings) {
            folder.isUsed = settings.Value()->usesLayerInfoFolder;
            copied = folder.path.TryAssign(settings.Value()->layerInfoFolder.View());
        } else {
            copied = Result<void>::Failure(settings.Error());
        }
    }

    if (!copied) {
        Log::Error(LogTerrainEditor, "The layer info folder setting could not be read: {Error}",
                   ErrorCodeName(copied.Error()));
        return Folder::Failure(copied.Error());
    }

    return Folder::Success(Move(folder));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
