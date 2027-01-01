#include "FoliageEditorTypeSource.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<bool> FoliageEditorTypeSource::Read(const AssetId& type, const Visitor& visit) noexcept {
    EditorPackageSet* const packages = services_.AssetPackages();
    const EditorPackageInfo* const package = packages != nullptr ? packages->Find(type) : nullptr;
    if (package == nullptr) {
        return Result<bool>::Success(false);
    }

    // World의 프레임 안에서 부르므로 에셋 패키지의 접근 범위를 연다. 대표 에셋은 이름이 빈
    // 자식이다.
    ObjectAccessScope scope(packages->Access());
    ObjectRegistry& registry = packages->Registry();
    auto asset = registry.FindChild(packages->Access(), package->package, StringView());
    if (!asset) {
        return Result<bool>::Failure(asset.Error());
    }

    visit.Execute(registry, packages->Access(), asset.Value());
    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
