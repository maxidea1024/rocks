#include "AssetAccess.h"

#include <AssetRuntime/AssetDiagnostic.h>

namespace rocks::clip_retarget {

Result<ObjectHandle> OpenAsset(EditorPackageSet& set, AssetId id, TypeId type,
                               AssetDiagnostic* failure) noexcept {
    auto package = set.Open(id, nullptr, failure);
    if (!package) {
        return package;
    }

    auto asset = set.Registry().FindChild(set.Access(), package.Value(), "");
    if (!asset) {
        return FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::None, asset.Error(), id);
    }

    auto opened = set.Registry().AcquireType(set.Access(), asset.Value());
    if (!opened) {
        return FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::None, opened.Error(), id);
    }

    return opened.Value().Id() == type
               ? Result<ObjectHandle>::Success(asset.Value())
               : FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::TypeMismatch,
                                         ErrorCode::TypeMismatch, id);
}

} // namespace rocks::clip_retarget
