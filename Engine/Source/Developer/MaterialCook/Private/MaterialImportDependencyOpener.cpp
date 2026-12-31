#include "MaterialCookLog.h"

#include <MaterialCook/MaterialImportDependencyOpener.h>

#include <AssetRuntime/AssetDiagnosticCode.h>

// 머티리얼 임포터의 의존 열기다(Docs/Design/MaterialSystem 6.12절 개정 56).
namespace rocks {

Result<ObjectHandle> MaterialImportDependencyOpener::Open(AssetId id,
                                                          AssetDiagnostic* failure) noexcept {
    auto opened = context_.OpenAsset(id);
    if (!opened) {
        if (failure != nullptr) {
            failure->code = AssetDiagnosticCode::MissingDependency;
            failure->related = id;
        }

        Log::Error(LogMaterialCook,
                   "Material import source {Path} references {Asset} that cannot "
                   "be opened ({Error})",
                   context_.Sources().IsEmpty() ? StringView() : context_.Sources()[0].path, id,
                   opened.Error());
        if (missing == AssetId{}) {
            missing = id;
        }

        return opened;
    }

    return context_.Registry().GetOutermost(context_.Access(), opened.Value());
}

} // namespace rocks
