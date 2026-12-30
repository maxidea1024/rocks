#include "TerrainCookWarnings.h"

#include <AssetDatabase/AssetIndex.h>

namespace rocks::terrain_tools {

Result<void> PushCookWarning(CookContext& context, AssetDiagnosticCode code,
                             const AssetId& related) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.code = code;
    warning.warning = true;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    warning.related = related;
    return context.warnings->TryPushBack(warning);
}

} // namespace rocks::terrain_tools
