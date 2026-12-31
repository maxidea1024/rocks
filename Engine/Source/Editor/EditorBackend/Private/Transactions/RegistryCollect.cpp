#include "RegistryCollect.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

void CollectNow(ObjectRegistry& registry, const ObjectAccessContext& access,
                const char* what) noexcept {
    const GcPhase phase = registry.CollectionPhase();
    Result<void> closed = Result<void>::Success();
    if (phase == GcPhase::Marking) {
        closed = registry.CancelCollection(access);
    } else if (phase != GcPhase::Idle) {
        closed = registry.FinishCollectionDeferringReclaim(access);
    }

    if (!closed) {
        Log::Warning(LogEditorBackend,
                     "{What} could not close the running incremental collection ({Error})", what,
                     ErrorCodeName(closed.Error()));
        return;
    }

    if (auto collected = registry.Collect(access); !collected) {
        Log::Warning(LogEditorBackend, "{What} could not collect the deleted objects ({Error})",
                     what, ErrorCodeName(collected.Error()));
    }
}

bool HasRunningReclaim(const ObjectRegistry& registry) noexcept {
    return registry.CollectionPhase() != GcPhase::Idle || registry.HasPendingReclaim();
}

} // namespace rocks::editor::detail
