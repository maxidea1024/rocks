// 열어 둔 grass 종류 읽기(Docs/Design/Terrain 6.8.4절 "편집 중인 종류").
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <TerrainEditor/Grass/TerrainEditorGrassTypes.h>

namespace rocks {

Result<bool> TerrainEditorGrassTypes::Read(const AssetId& id, const Visitor& visit) noexcept {
    EditorPackageSet* packages = services_.AssetPackages();
    const EditorPackageInfo* package = packages != nullptr ? packages->Find(id) : nullptr;
    if (package == nullptr) {
        return Result<bool>::Success(false);
    }

    // 지형 World의 프레임 안에서 부르므로 에셋 패키지의 접근 범위를 연다. 대표 에셋은 이름이 빈
    // 자식이다.
    ObjectAccessScope scope(packages->Access());
    ObjectRegistry& registry = packages->Registry();
    auto asset = registry.FindChild(packages->Access(), package->package, StringView());
    if (!asset) {
        return Result<bool>::Failure(asset.Error());
    }

    auto type = registry.Resolve<TerrainGrassType>(packages->Access(), asset.Value());
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    auto borrowed = type.Value().Get();
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    visit.Execute(*borrowed.Value());
    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
