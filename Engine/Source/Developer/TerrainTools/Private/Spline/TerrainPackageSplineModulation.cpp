// 에디터 패키지에서 읽는 spline 감쇠 변조(Docs/Design/Terrain 8.12.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/Spline/TerrainPackageSplineModulation.h>

namespace rocks {

Result<TerrainOpenedAsset> TerrainPackageSplineModulation::Open(const AssetId& asset) noexcept {
    using Opened = Result<TerrainOpenedAsset>;
    ObjectAccessScope scope(packages_.Access());
    auto package = packages_.Open(asset);
    if (!package) {
        return Opened::Failure(package.Error());
    }

    auto representative =
        packages_.Registry().FindChild(packages_.Access(), package.Value(), StringView());
    return representative ? Opened::Success(TerrainOpenedAsset{&packages_, package.Value(),
                                                               representative.Value()})
                          : Opened::Failure(representative.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
