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
    // 집합이 없으면 OpenAsset도 NotReady다(같은 조건).
    EditorPackageSet* set = services.AssetPackages();
    if (set == nullptr) {
        return Result<TerrainEditorOpenedAsset>::Failure(ErrorCode::NotReady);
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
