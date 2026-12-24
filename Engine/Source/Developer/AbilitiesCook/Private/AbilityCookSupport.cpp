#include "AbilityCookSupport.h"

#include <AssetDatabase/AssetIndex.h>

namespace rocks {

Result<void> AbilityCookFail(CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

StringView AbilityCookPath(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
}

} // namespace rocks
