#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphNames.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::plant {

Result<void> ReadPlantAssetName(editor::EditorAssetSession& session, AssetId asset,
                                String& out) noexcept {
    out.Clear();
    const auto entry = session.Service().Index().FindById(asset);
    if (!entry) {
        return Result<void>::Success();
    }

    auto path = session.Packages().Layout().ParsePath(entry.Value()->path.View());
    if (path) {
        return out.TryAssign(path.Value().Name());
    }

    return path.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(path.Error())
                                                  : Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
