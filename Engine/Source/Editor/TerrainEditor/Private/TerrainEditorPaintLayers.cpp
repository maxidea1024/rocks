#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>

namespace rocks {

Result<void> TerrainEditorPaintLayers::Find(const AssetId& layerInfo,
                                            TerrainPaintLayerBlend& out) noexcept {
    auto package = services_.OpenAsset(layerInfo);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    // OpenAsset이 성공하면 집합이 있다(같은 조건) — 방어 검사다.
    EditorPackageSet* set = services_.AssetPackages();
    if (set == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // OpenAsset은 패키지 객체를 준다 — 대표 에셋은 이름이 빈 자식이다.
    const ObjectAccessContext access = set->Access();
    auto representative = set->Registry().FindChild(access, package.Value(), StringView());
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    auto info = set->Registry().Resolve<TerrainLayerInfo>(access, representative.Value());
    if (!info) {
        return Result<void>::Failure(
            info.Error() == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : info.Error());
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return pointer.Value()->MakePaintLayerBlend(out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
