#include "ShellTexts.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

Result<void> ShellTexts::Resolve(const CatalogSnapshot& catalog) noexcept {
    if (!strings_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const Span<const LocalizedTextDesc> table(ShellTextTable);
    if (auto reserved = strings_.TryReserve(table.Size()); !reserved) {
        return reserved;
    }

    for (const LocalizedTextDesc& desc : table) {
        auto resolved = ResolveLocalizedText(strings_.GetAllocator(), desc, catalog);
        if (!resolved) {
            Log::Error(LogEditorFramework, "Shell text '{Key}' could not be resolved ({Error})",
                       desc.key, ErrorCodeName(resolved.Error()));
            return Result<void>::Failure(resolved.Error());
        }

        if (auto added = strings_.TryPushBack(Move(resolved.Value())); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
