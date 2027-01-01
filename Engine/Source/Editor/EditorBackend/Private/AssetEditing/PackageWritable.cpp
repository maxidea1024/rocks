#include "PackageWritable.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

Result<void> CheckPackagesWritable(EditorPackageSet& packages,
                                   Span<const ObjectHandle> objects) noexcept {
    for (const ObjectHandle object : objects) {
        auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        const EditorPackageInfo* info = packages.FindByPackage(outermost.Value());
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (info->readOnly || info->writeProtected) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
