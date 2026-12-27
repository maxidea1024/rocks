#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<TerrainEditorOpenedAsset> TerrainEditorOpenAsset(editor::EditorWorldServices& services,
                                                        const AssetId& asset) noexcept {
    EditorPackageSet* set = services.AssetPackages();
    if (set == nullptr) {
        // 열 수 없는 까닭은 OpenAsset이 안다(열린 World 없음 NotReady, 닫는 중 Busy).
        auto refused = services.OpenAsset(asset);
        return Result<TerrainEditorOpenedAsset>::Failure(refused ? ErrorCode::NotReady
                                                                 : refused.Error());
    }

    // 부르는 쪽이 지형 World의 객체를 읽는 중이어도(World::With) 에셋 패키지의 객체를 읽는다.
    ObjectAccessScope scope(set->Access());
    auto package = services.OpenAsset(asset);
    if (!package) {
        return Result<TerrainEditorOpenedAsset>::Failure(package.Error());
    }

    // OpenAsset은 패키지 객체를 준다 — 대표 에셋은 이름이 빈 자식이다.
    auto representative = set->Registry().FindChild(set->Access(), package.Value(), StringView());
    if (!representative) {
        return Result<TerrainEditorOpenedAsset>::Failure(representative.Error());
    }

    return Result<TerrainEditorOpenedAsset>::Success(
        TerrainEditorOpenedAsset{set, package.Value(), representative.Value()});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
