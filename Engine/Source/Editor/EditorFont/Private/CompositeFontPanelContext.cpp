#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CompositeFontPanelContext.h"

#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

bool CompositeFontPanelContext::Accept(const Result<void>& edited) noexcept {
    if (edited) {
        return true;
    }

    if (edited.Error() != ErrorCode::NotFound) {
        Log::Warning(LogEditorFont, "The font could not be changed ({Error})",
                     ErrorCodeName(edited.Error()));
    }

    requestSync.ExecuteIfBound();
    return false;
}

Result<void> CompositeFontPanelContext::WriteName(Name name, String& out) const noexcept {
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (name.IsNone()) {
        return out.TryAssign("None");
    }

    const auto lease = names->Acquire(name);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
