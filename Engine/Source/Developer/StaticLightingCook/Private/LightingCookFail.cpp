#include "LightingCookFail.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::static_lighting_cook {

Result<void> LightingCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                              AssetId related) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
    }

    return Result<void>::Failure(error);
}

} // namespace rocks::static_lighting_cook
