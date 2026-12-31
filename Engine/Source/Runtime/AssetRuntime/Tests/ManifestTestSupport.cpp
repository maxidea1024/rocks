#include "ManifestTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::asset_test {

bool CorruptAt(const AssetDiagnostic& failure, CookedManifestField field, uint64 detail,
               ErrorCode error) noexcept {
    return failure.code == AssetDiagnosticCode::CorruptPackage && failure.error == error &&
           failure.section == static_cast<uint32>(field) && failure.detail == detail;
}

bool ModelCorruptAt(const AssetDiagnostic& failure, CookedManifestField field,
                    uint64 detail) noexcept {
    return CorruptAt(failure, field, detail, ErrorCode::InvalidArgument);
}

} // namespace rocks::asset_test
