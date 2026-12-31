#include "FoliagePackageTypeSources.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<FoliageTypeSource> FoliagePackageTypeSources::Open(const AssetId& type) noexcept {
    using Out = Result<FoliageTypeSource>;
    ObjectAccessScope scope(packages_.Access());
    auto package = packages_.Open(type);
    if (!package) {
        return Out::Failure(package.Error());
    }

    // Open은 패키지를 준다. 대표 에셋은 이름이 빈 자식이다.
    ObjectRegistry& registry = packages_.Registry();
    auto asset = registry.FindChild(packages_.Access(), package.Value(), StringView());
    return asset ? Out::Success(FoliageTypeSource{&registry, asset.Value()})
                 : Out::Failure(asset.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
