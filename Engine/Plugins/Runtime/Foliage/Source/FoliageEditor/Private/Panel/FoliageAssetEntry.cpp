#include "FoliageAssetEntry.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks {

namespace {

// 마지막 '/'의 자리다. 없으면 NotFound다.
usize LastSlashOf(StringView path) noexcept {
    return path.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
}

} // namespace

const AssetIndexEntry* FindFoliageAsset(editor::EditorAssetSession* session,
                                        const AssetId& asset) noexcept {
    if (session == nullptr || !session->IsOpen()) {
        return nullptr;
    }

    const auto found = session->Service().Index().FindById(asset);
    return found ? found.Value() : nullptr;
}

StringView FoliageAssetName(StringView path) noexcept {
    const usize slash = LastSlashOf(path);
    return slash == StringView::NotFound ? path
                                         : path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
}

StringView FoliageAssetFolder(StringView path) noexcept {
    const usize slash = LastSlashOf(path);
    return slash == StringView::NotFound ? StringView() : path.SliceBytes(0, slash);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
